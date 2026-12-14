// Running hand-written rewrites, and checking them against the originals.
//
// Normally run_rewrite() just calls the rewrite. With VS2_CHECK_REWRITES=1
// it samples calls (the first 64 of every function, then one in 4096): it
// saves the machine state, runs the recompiled original, saves the result,
// restores the state, runs the rewrite and compares the two results:
//
//   * main memory, byte for byte (except the stack below
//     the caller's stack pointer, where the original kept its own frame);
//   * what the caller can see of the CPU: the result (r0 or fr0), the
//     callee-saved registers r8..r15, mach/macl, pr and fr12..fr15, the FPU
//     mode, gbr, the matrix bank (XMTRX), the store queues and the stack;
//   * emulated time and the interrupt state.
//
// A mismatch is reported with the first differing address or register;
// VS2_CHECK_REWRITES=abort stops the program there. A summary of checked
// calls per function is printed at exit.
//
//   * the hardware writes, in order: registers and the 32-byte blocks sent to
//     the tile accelerator and texture memory through the store queues. The
//     original performs them; the rewrite's are withheld and compared.
//
// The comparison replays the call, so it only works for functions whose
// effects can be undone or compared. An original that reads hardware or calls
// the BIOS cannot be replayed (the second read may differ), and one during
// which control leaves the function (a task switch, an interrupt) would have
// the rest of the game's work undone by the restore. Such a function is
// reported once, keeps the original's result, and from then on runs unchecked
// - the image/audio oracle covers it.
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "abi.h"

namespace vs2 {
extern uint64_t g_hwAccesses, g_hwOpaqueAccesses;
extern std::vector<uint32_t>* g_hwWriteLog;
extern bool g_hwWritesSuppressed;
extern uint32_t g_qacr[2];
extern bool g_traceHw;
extern uint32_t g_sq[2][8];
extern bool g_irqWindow;
}  // namespace vs2

namespace vs2::game {
namespace {

enum class CheckMode { Off, Report, Abort };

CheckMode check_mode() {
    const char* v = std::getenv("VS2_CHECK_REWRITES");
    if (!v || !*v || std::strcmp(v, "0") == 0) return CheckMode::Off;
    return std::strcmp(v, "abort") == 0 ? CheckMode::Abort : CheckMode::Report;
}
const CheckMode g_mode = check_mode();

// VS2_DISABLE_REWRITES=name,name,... (or "all"): run those functions' originals
// instead - to bisect a difference in the oracle without rebuilding.
struct DisabledRewrites {
    bool all = false;
    std::set<std::string> names;
    DisabledRewrites() {
        const char* v = std::getenv("VS2_DISABLE_REWRITES");
        if (!v) return;
        std::string list = v;
        for (size_t start = 0; start <= list.size();) {
            const size_t end = std::min(list.find(',', start), list.size());
            const std::string name = list.substr(start, end - start);
            if (name == "all")
                all = true;
            else if (!name.empty())
                names.insert(name);
            start = end + 1;
        }
    }
    bool contains(const char* name) const { return all || names.count(name) != 0; }
};
const DisabledRewrites g_disabled;
}  // namespace

bool g_rewritesRunDirectly = g_mode == CheckMode::Off && !g_disabled.all && g_disabled.names.empty() &&
                             std::getenv("VS2_BALL_JUMP") == nullptr;

// VS2_BALL_JUMP (a development aid): play_frame points g_ballWatch at the ball's sample array; every rewrite that
// changes it is noted, and play_frame prints the notes of the frame in which the ball jumps.
BallWatch g_ballWatch;

namespace {

struct FunctionStats {
    uint64_t calls = 0, checked = 0, mismatches = 0;
    bool touchesHardware = false;
};
std::map<std::string, FunctionStats>* g_stats = nullptr;

// Everything a function can change that the comparison looks at.
struct MachineState {
    // Main RAM only: writes to video or sound memory go through the hardware
    // path and are compared as hardware writes.
    std::vector<uint8_t> ram;
    uint32_t storeQueues[2][8];
    uint32_t queueAddressControl[2];
    Sh4Ctx cpu;
    uint64_t hwAccesses, interruptsTaken, taskSwitches;
    bool irqWindow;

    void capture() {
        ram.assign(g_ram, g_ram + kRamSize);
        std::memcpy(storeQueues, g_sq, sizeof storeQueues);
        std::memcpy(queueAddressControl, g_qacr, sizeof queueAddressControl);
        cpu = g_cpu;
        hwAccesses = g_hwAccesses;
        interruptsTaken = g_interruptsTaken;
        taskSwitches = g_taskSwitches;
        irqWindow = g_irqWindow;
    }
    void restore() const {
        std::memcpy(g_ram, ram.data(), kRamSize);
        std::memcpy(g_sq, storeQueues, sizeof storeQueues);
        std::memcpy(g_qacr, queueAddressControl, sizeof queueAddressControl);
        g_cpu = cpu;
        g_hwAccesses = hwAccesses;
        g_irqWindow = irqWindow;
    }
};

// The first calls of each function are checked, then one in 4096. VS2_CHECK_FIRST (default 64) lowers the first
// count for quick check runs; the full verification keeps the default.
bool should_check(const FunctionStats& s) {
    static const uint64_t first =
        std::getenv("VS2_CHECK_FIRST") ? std::strtoull(std::getenv("VS2_CHECK_FIRST"), nullptr, 10) : 64;
    return !s.touchesHardware && (s.calls <= first || s.calls % 4096 == 0);
}

// Stack below the caller's stack pointer: the original's own frame (saved
// registers, locals). Dead once it returns, so not compared.
constexpr uint32_t kDeadStackBytes = 64 * 1024;

// First difference between the original's result (`want`) and the live state
// the rewrite left, or an empty string. `entrySp` is r15 at the call.
std::string first_difference(const MachineState& want, uint32_t entrySp, ResultRegister result) {
    char buf[160];
    const uint32_t deadEnd = entrySp & 0xFFFFFF, deadBegin = deadEnd - std::min(deadEnd, kDeadStackBytes);
    // Index of the first differing byte of [from, to), found a block at a time with memcmp; `to` if none.
    const auto first_mismatch = [](const uint8_t* a, const uint8_t* b, size_t from, size_t to) {
        constexpr size_t kBlock = 4096;
        for (size_t i = from; i < to; i += kBlock) {
            const size_t n = std::min(kBlock, to - i);
            if (std::memcmp(a + i, b + i, n) == 0) continue;
            while (a[i] == b[i]) ++i;
            return i;
        }
        return to;
    };
    const auto memory = [&](const char* what, const std::vector<uint8_t>& w, const uint8_t* got, uint32_t base) {
        // The original's dead stack is not compared (RAM only): check the bytes before it and after it.
        const bool isRam = got == g_ram;
        const size_t deadFrom = isRam ? std::min<size_t>(deadBegin, w.size()) : w.size();
        const size_t deadTo = isRam ? std::min<size_t>(deadEnd, w.size()) : w.size();
        size_t i = first_mismatch(w.data(), got, 0, deadFrom);
        if (i == deadFrom) i = first_mismatch(w.data(), got, deadTo, w.size());
        if (i == w.size()) return false;
        std::snprintf(buf, sizeof buf, "%s byte at %08zx: original %02x, rewrite %02x", what, base + i, w[i], got[i]);
        return true;
    };
    if (memory("RAM", want.ram, g_ram, 0x0C000000)) return buf;

    const Sh4Ctx& w = want.cpu;
    const Sh4Ctx& g = g_cpu;
    const auto reg = [&](const char* name, uint64_t a, uint64_t b) {
        if (a == b) return false;
        std::snprintf(buf, sizeof buf, "%s: original %llx, rewrite %llx", name, (unsigned long long)a,
                      (unsigned long long)b);
        return true;
    };
    if (result == ResultRegister::R0 && reg("r0 (result)", w.r[0], g.r[0])) return buf;
    if (result == ResultRegister::FR0 && reg("fr0 (result)", w.fr.u[0], g.fr.u[0])) return buf;
    if (result == ResultRegister::AllRegisters) {
        static const char* const kScratch[] = {"r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7"};
        for (int i = 0; i < 8; ++i)
            if (reg(kScratch[i], w.r[i], g.r[i])) return buf;
        static const char* const kScratchFloat[] = {"fr0", "fr1", "fr2", "fr3", "fr4",  "fr5",
                                                    "fr6", "fr7", "fr8", "fr9", "fr10", "fr11"};
        for (int i = 0; i < 12; ++i)
            if (reg(kScratchFloat[i], w.fr.u[i], g.fr.u[i])) return buf;
        if (reg("T bit", w.t, g.t) || reg("fpul", w.fpul, g.fpul)) return buf;
    }
    static const char* const kSaved[] = {"r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int i = 8; i < 16; ++i)
        if (reg(kSaved[i - 8], w.r[i], g.r[i])) return buf;
    if (reg("return address (pc)", w.pc, g.pc) || reg("pr", w.pr, g.pr) || reg("gbr", w.gbr, g.gbr) ||
        reg("mach", w.mach, g.mach) || reg("macl", w.macl, g.macl) || reg("fpscr", w.fpscr, g.fpscr))
        return buf;
    for (int i = 12; i < 16; ++i)
        if (reg("fr12..fr15", w.fr.u[i], g.fr.u[i])) return buf;
    // The back bank holds the graphics library's current matrix (XMTRX).
    for (int i = 0; i < 16; ++i)
        if (reg("XMTRX (back FPU bank)", w.xf.u[i], g.xf.u[i])) return buf;
    for (int q = 0; q < 2; ++q)
        for (int i = 0; i < 8; ++i)
            if (reg("store queue", want.storeQueues[q][i], g_sq[q][i])) return buf;
    for (int q = 0; q < 2; ++q)
        if (reg("store queue address control (QACR)", want.queueAddressControl[q], g_qacr[q])) return buf;
    if (reg("sr", get_sr(&w) & ~SR_T, get_sr(&g) & ~SR_T) || reg("hardware accesses", want.hwAccesses, g_hwAccesses))
        return buf;
    if (reg("emulated time", w.cycles, g.cycles) || reg("interrupt window", want.irqWindow, g_irqWindow)) return buf;
    return {};
}

// First difference between the hardware writes of the original and of the rewrite (logs as src/hw/mem.cpp
// records them: address, size, then one value or, for a 32-byte store-queue block, eight words), or an empty string.
std::string first_write_difference(const std::vector<uint32_t>& want, const std::vector<uint32_t>& got) {
    char buf[320];
    constexpr uint32_t kBlockSize = 32;
    const auto describe = [](const std::vector<uint32_t>& log, size_t at, char* out, size_t outSize) {
        if (at >= log.size()) {
            std::snprintf(out, outSize, "nothing");
        } else if (log[at + 1] == kBlockSize) {
            std::snprintf(out, outSize, "block to %08x (%08x %08x %08x %08x %08x %08x %08x %08x)", log[at], log[at + 2],
                          log[at + 3], log[at + 4], log[at + 5], log[at + 6], log[at + 7], log[at + 8], log[at + 9]);
        } else {
            std::snprintf(out, outSize, "write%u %08x = %08x", log[at + 1], log[at], log[at + 2]);
        }
    };
    size_t w = 0, g = 0;
    for (int index = 0; w < want.size() || g < got.size(); ++index) {
        const size_t wantLength = w < want.size() ? (want[w + 1] == kBlockSize ? 10 : 3) : 0;
        const size_t gotLength = g < got.size() ? (got[g + 1] == kBlockSize ? 10 : 3) : 0;
        if (wantLength != gotLength || !std::equal(want.begin() + w, want.begin() + w + wantLength, got.begin() + g)) {
            char a[128], b[128];
            describe(want, w, a, sizeof a);
            describe(got, g, b, sizeof b);
            std::snprintf(buf, sizeof buf, "hardware write %d: original %s, rewrite %s", index, a, b);
            return buf;
        }
        w += wantLength;
        g += gotLength;
    }
    return {};
}

void print_summary() {
    std::fprintf(stderr, "[rewrite] checked calls per function:\n");
    for (const auto& [name, s] : *g_stats)
        std::fprintf(stderr, "[rewrite]   %-32s %10llu calls %8llu checked %6llu mismatches%s\n", name.c_str(),
                     (unsigned long long)s.calls, (unsigned long long)s.checked, (unsigned long long)s.mismatches,
                     s.touchesHardware ? "  (not replayable: covered by the oracle)" : "");
}

}  // namespace

static void run_rewrite_checked(Sh4Ctx* c, uint32_t address, RcFunc original, RcFunc rewrite, const char* name,
                                ResultRegister result);

void run_rewrite(Sh4Ctx* c, uint32_t address, RcFunc original, RcFunc rewrite, const char* name,
                 ResultRegister result) {
    if (g_ballWatch.size == 0) return run_rewrite_checked(c, address, original, rewrite, name, result);
    uint8_t before[BallWatch::kMaxSize];
    const uint32_t base = g_ballWatch.base, size = g_ballWatch.size;
    for (uint32_t i = 0; i < size; ++i) before[i] = load<uint8_t>(base + i);
    run_rewrite_checked(c, address, original, rewrite, name, result);
    if (g_ballWatch.base != base) return;
    for (uint32_t i = 0; i < size; ++i)
        if (load<uint8_t>(base + i) != before[i]) {
            g_ballWatch.note(name, i & ~3u, c->pr);
            break;
        }
}

static void run_rewrite_checked(Sh4Ctx* c, uint32_t address, RcFunc original, RcFunc rewrite, const char* name,
                                ResultRegister result) {
    // Every recompiled function starts with a safe point where a pending
    // interrupt is taken; keep it so the rewrite takes interrupts at the
    // same moment the original did.
    RC_CHECK(c, address);
    // A rewrite called while another one is being checked (from inside its
    // original's or its rewrite's replay) is checked too, with its own pair of
    // snapshots: a check leaves exactly the state the rewrite alone would, so
    // the enclosing replay sees no difference. Some functions only ever run
    // that way (a one-time relocation called from a checked loader).
    // Checks nest only within one task: once a task switch happens during a
    // check, other tasks' rewrites run unchecked until it ends (the snapshots
    // and the depth are shared, and the enclosing check is not replayable then
    // anyway).
    constexpr int kMaxDepth = 4;
    static int depth = 0;
    static uint64_t switchesAtOutermostCheck = 0;
    if (g_disabled.contains(name)) {
        original(c);
        return;
    }
    if (g_mode == CheckMode::Off || result == ResultRegister::Never || depth == kMaxDepth ||
        (depth > 0 && g_taskSwitches != switchesAtOutermostCheck)) {
        rewrite(c);
        return;
    }
    if (!g_stats) {
        g_stats = new std::map<std::string, FunctionStats>;
        std::atexit(print_summary);
    }
    FunctionStats& stats = (*g_stats)[name];
    ++stats.calls;
    if (!should_check(stats)) {
        rewrite(c);
        return;
    }

    static MachineState snapshots[kMaxDepth][2];
    static std::vector<uint32_t> writeLogs[kMaxDepth][2];
    MachineState& before = snapshots[depth][0];
    MachineState& expected = snapshots[depth][1];
    std::vector<uint32_t>& originalWrites = writeLogs[depth][0];
    std::vector<uint32_t>& rewriteWrites = writeLogs[depth][1];
    std::vector<uint32_t>* const enclosingLog = g_hwWriteLog;
    const bool enclosingSuppressed = g_hwWritesSuppressed;
    if (depth == 0) switchesAtOutermostCheck = g_taskSwitches;
    before.capture();
    const uint64_t opaqueBefore = g_hwOpaqueAccesses;

    // The original runs for real (or, inside an enclosing replay, as withheld as that replay is); its hardware
    // writes are what the enclosing check, if any, sees of this call.
    originalWrites.clear();
    g_hwWriteLog = &originalWrites;
    ++depth;
    original(c);
    --depth;
    g_hwWriteLog = enclosingLog;
    if (enclosingLog) enclosingLog->insert(enclosingLog->end(), originalWrites.begin(), originalWrites.end());

    const char* leftFunction = g_hwOpaqueAccesses != opaqueBefore            ? "reads hardware"
                               : g_taskSwitches != before.taskSwitches       ? "switches tasks"
                               : g_interruptsTaken != before.interruptsTaken ? "was interrupted"
                                                                             : nullptr;
    if (leftFunction) {
        // Effects outside the replayable state happened; keep the original's result.
        stats.touchesHardware = true;
        std::fprintf(stderr, "[rewrite] %s %s: not checked by replay\n", name, leftFunction);
        return;
    }
    expected.capture();
    before.restore();
    // VS2_TRACE_HW_IN=<name>: list the hardware accesses of that rewrite's replays, which pinpoints a
    // "hardware accesses" or "hardware write" mismatch.
    static const char* traced = std::getenv("VS2_TRACE_HW_IN");
    const bool enclosingTrace = g_traceHw;
    g_traceHw = enclosingTrace || (traced && std::strcmp(traced, name) == 0);
    rewriteWrites.clear();
    g_hwWriteLog = &rewriteWrites;
    g_hwWritesSuppressed = true;
    ++depth;
    rewrite(c);
    --depth;
    g_hwWriteLog = enclosingLog;
    g_hwWritesSuppressed = enclosingSuppressed;
    g_traceHw = enclosingTrace;
    ++stats.checked;

    std::string diff = first_difference(expected, before.cpu.r[15], result);
    if (diff.empty()) diff = first_write_difference(originalWrites, rewriteWrites);
    if (diff.empty()) return;
    ++stats.mismatches;
    // Where the RAM differs overall (dead stack included): how many bytes, the first and the last.
    size_t differing = 0, firstAt = 0, lastAt = 0;
    for (size_t i = 0; i < expected.ram.size(); ++i) {
        if (expected.ram[i] == g_ram[i]) continue;
        if (differing++ == 0) firstAt = i;
        lastAt = i;
    }
    std::fprintf(stderr, "[rewrite] MISMATCH in %s (call %llu, r4=%08x r5=%08x r6=%08x r7=%08x sp=%08x): %s"
                 " [RAM differs in %zu bytes, %08zx..%08zx]\n", name,
                 (unsigned long long)stats.calls, before.cpu.r[4], before.cpu.r[5], before.cpu.r[6], before.cpu.r[7],
                 before.cpu.r[15], diff.c_str(), differing, 0x0C000000 + firstAt, 0x0C000000 + lastAt);
    {   // TEMP DEBUG (checkfix): every differing byte with its offset from the entry sp
        int shown = 0;
        const size_t spAt = before.cpu.r[15] & 0xFFFFFF;
        for (size_t i = 0; i < expected.ram.size() && shown < 96; ++i) {
            if (expected.ram[i] == g_ram[i]) continue;
            if (i < spAt && spAt - i <= 65536) continue;
            std::fprintf(stderr, "[dbg] %08zx sp%+lld orig %02x rew %02x\n", 0x0C000000 + i,
                         (long long)i - (long long)spAt, expected.ram[i], g_ram[i]);
            ++shown;
        }
        std::fprintf(stderr, "[dbg] exit sp orig %08x rew %08x\n", expected.cpu.r[15], g_cpu.r[15]);
    }
    if (g_mode == CheckMode::Abort) std::exit(3);
}

}  // namespace vs2::game
