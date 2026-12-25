// Running hand-written rewrites, and checking them against the originals.
//
// Normally run_rewrite() just calls the rewrite. With VS2_CHECK_REWRITES=1
// it samples calls (the first 64 of every function, then one in 4096): it
// saves the machine state, runs the original, saves the result,
// restores the state, runs the rewrite and compares the two results:
//
//   * main memory, byte for byte (except the stack below
//     the caller's stack pointer, where the original kept its own frame);
//   * what the caller can see of the CPU: the result (r0 or fr0), the
//     callee-saved registers r8..r15, mach, pr and fr12..fr15, the FPU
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
#include <setjmp.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "abi.h"
#include "cheats.h"
#include "last_float.h"
#include "rewrite_trial.h"

#ifdef _WIN32   // no signals: only VS2_CHECK_FUZZ, which needs them, ends a call early
#define sigjmp_buf jmp_buf
#define sigsetjmp(place, mask) setjmp(place)
#define siglongjmp longjmp
#endif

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

#ifdef VS2_ADDRESS_CHECK
void note_address(const char* file, int line, uint32_t address) {
    static std::set<std::pair<std::string, int>> known;
    if (known.emplace(file, line).second) std::fprintf(stderr, "[address] %s:%d %08x\n", file, line, address);
}
#endif

// VS2_CHECK_FROM=<frame>: nothing is compared (or replaced by VS2_DISABLE_REWRITES) before that frame, so a session
// gets there at full speed.
static const uint64_t g_checkFrom = [] {
    const char* v = std::getenv("VS2_CHECK_FROM");
    return v ? std::strtoull(v, nullptr, 10) : 0;
}();
bool g_rewritesRunDirectly = g_checkFrom > 0 ||
                             (g_mode == CheckMode::Off && !g_disabled.all && g_disabled.names.empty() &&
                              std::getenv("VS2_BALL_JUMP") == nullptr);

void rewrite_check_frame(uint64_t frame) {
    if (g_checkFrom == 0 || !g_rewritesRunDirectly || frame < g_checkFrom) return;
    g_cpu.fr.f[4] = g_lastFloat;   // where last_float() looks from now on
    g_rewritesRunDirectly = false;
}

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

// The trial call that is running (try_call), as run_rewrite_checked finds and leaves it.
struct RunningTrial {
    bool compared = false, inRewrite = false, usedDevices = false;
    std::string difference;
};
RunningTrial g_trial;

int g_checkDepth = 0;   // comparisons inside comparisons

// The first calls of each function are checked, then one in 4096. VS2_CHECK_FIRST (default 64) lowers the first
// count for quick check runs; the full verification keeps the default.
bool should_check(const FunctionStats& s) {
    static const uint64_t first =
        std::getenv("VS2_CHECK_FIRST") ? std::strtoull(std::getenv("VS2_CHECK_FIRST"), nullptr, 10) : 64;
    return !s.touchesHardware && (s.calls <= first || s.calls % 4096 == 0);
}

// Stack below the caller's stack pointer: the original's own frame (saved
// registers, locals). Dead once it returns, so not compared. Pieces that release
// their caller's frame on exit also leave that frame dead (see first_difference). The arguments the caller left on
// the stack belong to the function called, which may use them as variables: they are dead as well.
constexpr uint32_t kDeadStackBytes = 64 * 1024;

// What the rewrites run by the current outermost check noted as undefined (undefined_value): address (RAM, a store
// queue or the TA's FIFO) and size.
std::vector<std::pair<uint32_t, uint32_t>> g_undefined;

// Makes `want` agree with the live state where the original's result has no defined value.
// `wantWrites` and `gotWrites` are the hardware writes of both, laid out as first_write_difference describes.
void leave_out_undefined(MachineState& want, std::vector<uint32_t>& wantWrites, const std::vector<uint32_t>& gotWrites) {
    for (const auto& [address, bytes] : g_undefined)
        for (uint32_t a = address; a < address + bytes; a += 4) {
            if ((a & 0xFC000000u) == 0xE0000000u) {
                want.storeQueues[(a >> 5) & 1][(a >> 2) & 7] = g_sq[(a >> 5) & 1][(a >> 2) & 7];
            } else if (is_ram(a)) {
                std::memcpy(&want.ram[a & 0xFFFFFF], g_ram + (a & 0xFFFFFF), 4);
            }
        }
    // Blocks sent to the TA. Its FIFO has few addresses, so a block counts as the noted one only when the parameter
    // control word (word 0) agrees as well.
    constexpr uint32_t kBlockSize = 32;
    for (size_t at = 0; at + 1 < wantWrites.size() && at + 1 < gotWrites.size();) {
        if (wantWrites[at] != gotWrites[at] || wantWrites[at + 1] != gotWrites[at + 1]) return;
        if (wantWrites[at + 1] != kBlockSize) {
            at += 3;
            continue;
        }
        if (wantWrites[at + 2] == gotWrites[at + 2])
            for (const auto& [address, bytes] : g_undefined)
                for (uint32_t word = 1; word < 8; ++word)
                    if (wantWrites[at] + 4 * word - address < bytes) wantWrites[at + 2 + word] = gotWrites[at + 2 + word];
        at += 10;
    }
}

// First difference between the original's result (`want`) and the live state
// the rewrite left, or an empty string. `entrySp` is r15 at the call, where `argumentBytes` of arguments start.
std::string first_difference(const MachineState& want, uint32_t entrySp, uint32_t argumentBytes,
                             ResultRegister result) {
    char buf[160];
    // A piece that pops its caller's frame (exits with sp above the entry sp) leaves that frame dead too: the dead
    // window runs up to the original's exit sp in that case. A rewrite that exits with another sp fails on r15.
    const uint32_t exitSp = want.cpu.r[15];
    const uint32_t deadEnd = std::max(exitSp, entrySp + argumentBytes) & 0xFFFFFF;
    const uint32_t deadBegin = (entrySp & 0xFFFFFF) - std::min(entrySp & 0xFFFFFF, kDeadStackBytes);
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
        // A word that points into that stack in both is a saved stack pointer or the address of a local (the AI record
        // keeps one at +0xAC): it means nothing any more, and the rewrite's locals lie elsewhere.
        const auto dangling = [&](size_t at) {
            const auto dead = [&](const uint8_t* bytes) {
                uint32_t word;
                std::memcpy(&word, bytes + (at & ~size_t{3}), 4);
                return is_ram(word) && (word & 0xFFFFFF) >= deadFrom && (word & 0xFFFFFF) <= deadTo;
            };
            return isRam && dead(w.data()) && dead(got);
        };
        const auto mismatch_between = [&](size_t from, size_t to) {
            size_t at = first_mismatch(w.data(), got, from, to);
            while (at < to && dangling(at)) at = first_mismatch(w.data(), got, std::min((at & ~size_t{3}) + 4, to), to);
            return at;
        };
        size_t i = mismatch_between(0, deadFrom);
        if (i >= deadFrom) i = mismatch_between(deadTo, w.size());
        if (i >= w.size()) return false;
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
        reg("mach", w.mach, g.mach) || reg("fpscr", w.fpscr, g.fpscr))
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
    // Entering an original closes an open window in which no interrupt is due; a rewrite may leave that to its caller.
    if (reg("interrupt window", want.irqWindow || g_irqWindow, g_irqWindow)) return buf;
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

void note_undefined(uint32_t address, uint32_t bytes) { g_undefined.emplace_back(address, bytes); }

static void run_rewrite_checked(Sh4Ctx* c, uint32_t address, RcFunc rewrite, const char* name,
                                ResultRegister result, uint32_t argumentBytes);

// VS2_CHECK_CALLS=<file> (a development aid, with VS2_CHECK_REWRITES): checks functions that ordinary play hardly ever
// reaches. Each line is
//     <function> <call> <address> [r4 [r5 [r6 [r7]]]] [b|h|w:<place>=<value> ...]
// - when the rewrite named <function> is called for the <call>-th time, the function at <address> is called there (so
// with that moment's memory, context and stack) with these arguments, after the listed bytes, halfwords or words are
// stored; it is checked like any other call and then everything is put back. A value is a hexadecimal number, or a
// chain of loads from the match context in r14: @34 is the word at r14 + 34, @c4@d00 the word at d00 beyond the word
// at c4. A place is a value with an optional +<hex>. Hardware writes of these calls are withheld.
struct ScriptedCall {
    std::string trigger;
    unsigned long long call = 0;
    uint32_t address = 0;
    std::vector<std::string> arguments, stores;
};

static uint32_t scripted_value(const std::string& text) {
    if (text.empty() || text[0] != '@') return static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 16));
    uint32_t value = g_cpu.r[14];
    for (size_t at = 0; at != std::string::npos; at = text.find('@', at + 1)) {
        value = load<uint32_t>(value + static_cast<uint32_t>(std::strtoul(text.c_str() + at + 1, nullptr, 16)));
    }
    return value;
}

static std::vector<ScriptedCall> read_scripted_calls() {
    std::vector<ScriptedCall> calls;
    const char* path = std::getenv("VS2_CHECK_CALLS");
    if (!path) return calls;
    std::ifstream file(path);
    for (std::string line; std::getline(file, line);) {
        std::istringstream words(line.substr(0, line.find('#')));
        ScriptedCall call;
        std::string word;
        if (!(words >> call.trigger >> call.call >> word)) continue;
        call.address = scripted_value(word);
        while (words >> word) (word.find('=') == std::string::npos ? call.arguments : call.stores).push_back(word);
        calls.push_back(call);
    }
    return calls;
}

static void run_scripted_calls(const char* name) {
    static const std::vector<ScriptedCall> calls = read_scripted_calls();
    static std::map<std::string, unsigned long long> seen;
    static bool running = false;
    if (calls.empty() || running) return;
    const unsigned long long count = ++seen[name];
    for (const ScriptedCall& call : calls) {
        if (call.call != count || call.trigger != name) continue;
        running = true;
        const TrialResult result = try_call(call.address, [&call] {
            for (const std::string& text : call.stores) {
                const size_t equals = text.find('='), plus = text.find('+');
                uint32_t place = scripted_value(text.substr(2, std::min(equals, plus) - 2));
                if (plus != std::string::npos) place += scripted_value(text.substr(plus + 1, equals - plus - 1));
                const uint32_t value = scripted_value(text.substr(equals + 1));
                if (text[0] == 'b') store<uint8_t>(place, static_cast<uint8_t>(value));
                if (text[0] == 'h') store<uint16_t>(place, static_cast<uint16_t>(value));
                if (text[0] == 'w') store<uint32_t>(place, value);
            }
            uint32_t arguments[4];
            const size_t given = std::min<size_t>(call.arguments.size(), 4);
            for (size_t i = 0; i < given; ++i) arguments[i] = scripted_value(call.arguments[i]);
            std::copy_n(arguments, given, g_cpu.r + 4);
            std::fprintf(stderr, "[rewrite] scripted call of %08x (r4=%08x r5=%08x r6=%08x r7=%08x)\n", call.address,
                         g_cpu.r[4], g_cpu.r[5], g_cpu.r[6], g_cpu.r[7]);
        });
        static const char* const kOutcomes[] = {"same", "MISMATCH", "not comparable", "the original stops",
                                                "MISMATCH, the rewrite stops"};
        std::fprintf(stderr, "[rewrite] scripted call of %08x: %s %s\n", call.address,
                     kOutcomes[static_cast<int>(result.outcome)], result.detail.c_str());
        running = false;
    }
}

static sigjmp_buf g_trialEntry;

void abandon_trial(int signal) { siglongjmp(g_trialEntry, signal); }

TrialResult try_call(uint32_t address, const std::function<void()>& prepare) {
    static MachineState before;
    before.capture();
    static bool suppressed;                    // static: they outlive the jump of abandon_trial
    static std::vector<uint32_t>* log;
    static uint64_t nextEvent;
    static uint32_t spin;
    static int depth;
    static TrialResult result;
    suppressed = g_hwWritesSuppressed;
    log = g_hwWriteLog;
    nextEvent = g_rcNextEvent;
    spin = g_rcSpin;
    depth = g_checkDepth;
    result = {Trial::NotComparable, {}, false, 0};
    g_hwWritesSuppressed = true;
    g_trialCall = true;
    g_trial = {};
    if (const int signal = sigsetjmp(g_trialEntry, 1)) {
        result.outcome = g_trial.inRewrite ? Trial::RewriteAbandoned : Trial::OriginalAbandoned;
        result.signal = signal;
        result.detail = "signal " + std::to_string(signal);
    } else try {
        prepare();
        constexpr uint32_t kReturn = 0x0C010000;   // any address: the call only has to come back to it
        g_cpu.pr = kReturn;
        g_cpu.pendingIrq = 0;
        rc_call(&g_cpu, address, kReturn);
    } catch (const TrialAbandoned& stop) {
        if (!g_trial.compared) {   // else it stopped after the comparison, by returning elsewhere for one
            result.outcome = g_trial.inRewrite ? Trial::RewriteAbandoned : Trial::OriginalAbandoned;
            result.detail = stop.why;
        }
    }
    if (g_trial.compared) {
        result.outcome = g_trial.difference.empty() ? Trial::Same : Trial::Different;
        result.detail = g_trial.difference;
    }
    result.usedDevices = g_trial.usedDevices;
    g_trialCall = false;
    g_hwWritesSuppressed = suppressed;
    g_hwWriteLog = log;
    g_checkDepth = depth;
    g_rcNextEvent = nextEvent;
    g_rcSpin = spin;
    before.restore();
    return result;
}

void run_rewrite(Sh4Ctx* c, uint32_t address, RcFunc rewrite, const char* name,
                 ResultRegister result, uint32_t argumentBytes) {
    if (g_ballWatch.size == 0) return run_rewrite_checked(c, address, rewrite, name, result, argumentBytes);
    uint8_t before[BallWatch::kMaxSize];
    const uint32_t base = g_ballWatch.base, size = g_ballWatch.size;
    for (uint32_t i = 0; i < size; ++i) before[i] = load<uint8_t>(base + i);
    run_rewrite_checked(c, address, rewrite, name, result, argumentBytes);
    if (g_ballWatch.base != base) return;
    for (uint32_t i = 0; i < size; ++i)
        if (load<uint8_t>(base + i) != before[i]) {
            g_ballWatch.note(name, i & ~3u, c->pr);
            break;
        }
}

static void run_rewrite_checked(Sh4Ctx* c, uint32_t address, RcFunc rewrite, const char* name,
                                ResultRegister result, uint32_t argumentBytes) {
    // Every function starts with a safe point where a pending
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
    int& depth = g_checkDepth;
    static uint64_t switchesAtOutermostCheck = 0;
    if (g_disabled.contains(name)) {
        run_original(c, address);
        return;
    }
    if (g_mode == CheckMode::Off || result == ResultRegister::Never || depth == (g_trialCall ? 1 : kMaxDepth) ||
        (depth > 0 && g_taskSwitches != switchesAtOutermostCheck)) {
        rewrite(c);
        return;
    }
    if (!g_trialCall) {
        fuzz_observe(name, depth == 0);
        if (depth == 0) run_scripted_calls(name);
    }
    if (!g_stats) {
        g_stats = new std::map<std::string, FunctionStats>;
        std::atexit(print_summary);
    }
    FunctionStats& stats = (*g_stats)[name];
    if (!g_trialCall) ++stats.calls;
    if (!g_trialCall && !should_check(stats)) {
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
    if (depth == 0) {
        switchesAtOutermostCheck = g_taskSwitches;
        g_undefined.clear();
    }
    before.capture();
    const uint64_t opaqueBefore = g_hwOpaqueAccesses;

    // The original runs for real (or, inside an enclosing replay, as withheld as that replay is); its hardware
    // writes are what the enclosing check, if any, sees of this call.
    originalWrites.clear();
    g_hwWriteLog = &originalWrites;
    ++depth;
    run_original(c, address);
    // The tree drawer's entries make the walk return to their epilogue (model_tree_draw.cpp).
    constexpr uint32_t kTreeEpilogue = 0x0C045AF4;
    if (c->pc == kTreeEpilogue && before.cpu.pr != kTreeEpilogue) rc_jump(c, kTreeEpilogue);
    --depth;
    g_hwWriteLog = enclosingLog;
    if (enclosingLog) enclosingLog->insert(enclosingLog->end(), originalWrites.begin(), originalWrites.end());

    const char* leftFunction = g_hwOpaqueAccesses != opaqueBefore            ? "reads hardware"
                               : g_taskSwitches != before.taskSwitches       ? "switches tasks"
                               : g_interruptsTaken != before.interruptsTaken ? "was interrupted"
                                                                             : nullptr;
    if (g_trialCall) {
        g_trial.usedDevices = g_hwAccesses != before.hwAccesses;
        if (leftFunction) return;
    }
    if (leftFunction) {
        // Effects outside the replayable state happened; keep the original's result.
        stats.touchesHardware = true;
        std::fprintf(stderr, "[rewrite] %s %s: not checked by replay\n", name, leftFunction);
        return;
    }
    expected.capture();
    before.restore();
    // The original's waits take time and the hardware has moved with it: the clock does not go back.
    g_cpu.cycles = expected.cpu.cycles;
    // VS2_TRACE_HW_IN=<name>: list the hardware accesses of that rewrite's replays, which pinpoints a
    // "hardware accesses" or "hardware write" mismatch.
    static const char* traced = std::getenv("VS2_TRACE_HW_IN");
    const bool enclosingTrace = g_traceHw;
    g_traceHw = enclosingTrace || (traced && std::strcmp(traced, name) == 0);
    rewriteWrites.clear();
    g_hwWriteLog = &rewriteWrites;
    g_hwWritesSuppressed = true;
    ++depth;
    g_trial.inRewrite = true;
    rewrite(c);
    g_trial.inRewrite = false;
    --depth;
    g_hwWriteLog = enclosingLog;
    g_hwWritesSuppressed = enclosingSuppressed;
    g_traceHw = enclosingTrace;
    if (!g_trialCall) ++stats.checked;

    leave_out_undefined(expected, originalWrites, rewriteWrites);
    std::string diff = first_difference(expected, before.cpu.r[15], argumentBytes, result);
    if (diff.empty()) diff = first_write_difference(originalWrites, rewriteWrites);
    if (g_trialCall) {
        g_trial.compared = true;
        g_trial.difference = diff;
        return;
    }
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
    if (std::getenv("VS2_CHECK_BYTES")) {   // each differing byte above the stack pointer or outside the stack
        size_t listed = 0;
        for (size_t i = 0; i < expected.ram.size() && listed < 200; ++i) {
            const uint32_t at = 0x0C000000 + static_cast<uint32_t>(i);
            if (expected.ram[i] == g_ram[i] || (at < before.cpu.r[15] && at > before.cpu.r[15] - 0x1000)) continue;
            std::fprintf(stderr, "  %08x:%02x/%02x%s", at, expected.ram[i], g_ram[i], ++listed % 8 == 0 ? "\n" : "");
        }
        std::fprintf(stderr, "\n");
    }
    if (g_mode == CheckMode::Abort) std::exit(3);
}

}  // namespace vs2::game
