// Runtime for recompiled code: dispatch, interrupt delivery, fallbacks.
#include <unordered_set>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <set>
#include <dlfcn.h>
#include <execinfo.h>
#include "rc_runtime.h"
#include "rc_funcs.h"   // generated: function names + F_<address> aliases

namespace vs2 {

uint64_t g_rcNextEvent = 0;
int irq_pending_level(uint32_t* intevt);
uint64_t g_rcMisses = 0;

static FILE* g_seeds = nullptr;

// O(1) dispatch: a flat table over the code range, indexed by halfword address.
constexpr uint32_t kCodeLo = 0x0C000000, kCodeHi = 0x0C240000;
static RcFunc* g_dispatch = nullptr;
static void build_dispatch() {
    g_dispatch = new RcFunc[(kCodeHi - kCodeLo) / 2]();
    for (unsigned i = 0; i < g_rcTableSize; ++i) {
        const uint32_t a = g_rcTable[i].addr;
        if (a >= kCodeLo && a < kCodeHi) g_dispatch[(a - kCodeLo) / 2] = g_rcTable[i].fn;
    }
}
static RcFunc lookup(uint32_t a) {
    a &= 0x1FFFFFFF;
    if (a >= kCodeLo && a < kCodeHi) {
        if (!g_dispatch) build_dispatch();
        return g_dispatch[(a - kCodeLo) / 2];
    }
    size_t lo = 0, hi = g_rcTableSize;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (g_rcTable[mid].addr < a)
            lo = mid + 1;
        else
            hi = mid;
    }
    return (lo < g_rcTableSize && g_rcTable[lo].addr == a) ? g_rcTable[lo].fn : nullptr;
}

// Code the recompiler did not see. The game executable contains no
// interpreter: record the address as a seed for the next ./build.sh and stop.
[[noreturn]] static void fallback(Sh4Ctx* c, uint32_t target, uint32_t ret) {
    (void)c;
    std::fprintf(stderr, "[rc] MISS %08x (ret %08x): not recompiled\n", target, ret);
    if (!g_seeds) {
        std::string p = getenv("VS2_SEEDS")
                            ? getenv("VS2_SEEDS")
                            : std::string(getenv("XDG_DATA_HOME")
                                              ? getenv("XDG_DATA_HOME")
                                              : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") +
                                  "/vs2-native/seeds.txt";
        g_seeds = std::fopen(p.c_str(), "a");
    }
    if (g_seeds) {
        std::fprintf(g_seeds, "%08x\n", target & 0x1FFFFFFF);
        std::fflush(g_seeds);
    }
    std::fprintf(
        stderr,
        "\nThis code path was not recompiled yet. It has been recorded in ~/.local/share/vs2-native/seeds.txt;\n"
        "run ./build.sh again to include it.\n");
    sh4_fatal("recompiler coverage miss", target);
}

void rc_not_migrated(Sh4Ctx* c, uint32_t fn, const char* name) {
    static std::unordered_set<uint32_t> seen;
    fn &= 0x1FFFFFFF;
    if (!seen.insert(fn).second) return;   // each function is recorded once per run
    static const bool strict = getenv("VS2_MIGRATE_STRICT") != nullptr;
    std::fprintf(stderr, "[migrate] not migrated: %08x %s (called from %08x)\n", fn, name, c->pr);
    std::string path = getenv("VS2_MIGRATE_LOG")
                           ? getenv("VS2_MIGRATE_LOG")
                           : std::string(getenv("XDG_DATA_HOME")
                                             ? getenv("XDG_DATA_HOME")
                                             : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") +
                                 "/vs2-native/not_migrated.txt";
    if (FILE* f = std::fopen(path.c_str(), "a")) {
        std::fprintf(f, "%08x %s called-from %08x\n", fn, name, c->pr);
        std::fclose(f);
    }
    if (strict) {
        std::fflush(stderr);
        std::_Exit(3);
    }
}

[[noreturn]] void rc_pruned(Sh4Ctx* c, uint32_t fn) { fallback(c, fn, c->pr); }

void rc_call(Sh4Ctx* c, uint32_t target, uint32_t ret) {
    if (bios_is_hle(target)) {
        bios_call(c, target);
        c->pc = c->pr;
        return;
    }
    if (RcFunc f = lookup(target)) {
        f(c);
        RC_RET(c, ret, target);
        return;
    }
    fallback(c, target, ret);
}

void rc_jump(Sh4Ctx* c, uint32_t target) {
    const uint32_t ret = c->pr;
    if (bios_is_hle(target)) {
        bios_call(c, target);
        c->pc = c->pr;
        return;
    }
    if (RcFunc f = lookup(target)) {
        f(c);
        return;
    }
    fallback(c, target, ret);
}

// Control "returned" somewhere other than the call site (e.g. `lds rX,pr; rts`
// used as a jump). Trampoline: keep running from wherever control went until it
// comes back to the expected return address.
void rc_ret_mismatch(Sh4Ctx* c, uint32_t ret, uint32_t site) {
    static std::set<uint64_t> logged;
    while ((c->pc & 0x1FFFFFFF) != (ret & 0x1FFFFFFF) && !g_quit) {
        const uint32_t t = c->pc;
        static std::map<uint64_t, uint64_t> counts;
        if (++counts[((uint64_t)site << 32) | (t & 0x1FFFFFFF)] == 100)
            std::fprintf(stderr, "[rc] WARNING: repeated non-local transfer %08x -> %08x (host stack grows)\n", site,
                         t);
        if (logged.insert(((uint64_t)site << 32) | (t & 0x1FFFFFFF)).second && g_logLevel >= 1)
            std::fprintf(stderr, "[rc] non-local transfer from site %08x to %08x (expected return %08x)\n", site, t,
                         ret);
        if (bios_is_hle(t)) {
            bios_call(c, t);
            c->pc = c->pr;
            continue;
        }
        if (RcFunc f = lookup(t))
            f(c);
        else
            fallback(c, t, ret);
    }
}
void rc_fell_off_end(Sh4Ctx*, uint32_t fn) { sh4_fatal("control reached the end of a recompiled function", fn); }
void rc_bad_slot(Sh4Ctx*, uint32_t pc) { sh4_fatal("illegal delay slot", pc); }
void rc_bad_op(Sh4Ctx*, uint32_t pc) { sh4_fatal("undecodable instruction reached", pc); }

uint32_t g_rcSpin = 0;
uint32_t g_rcSpinLimit =
    getenv("VS2_SPIN_LIMIT") ? (uint32_t)strtoul(getenv("VS2_SPIN_LIMIT"), nullptr, 0) : (4u << 20);
static std::map<uint32_t, uint64_t>* g_spinSites;
static void rc_spin_report() {
    for (auto& [pc, n] : *g_spinSites)
        std::fprintf(stderr, "[timing] spin site %08x x%llu\n", pc, (unsigned long long)n);
}
static void rc_spin_idle(uint32_t pc) {
    if (!g_spinSites) {
        g_spinSites = new std::map<uint32_t, uint64_t>;
        std::atexit(rc_spin_report);
    }
    if ((*g_spinSites)[pc & 0x1FFFFFFF]++ == 0) {
        std::fprintf(stderr, "[timing] spin loop at %08x treated as idle (make it an explicit idle point)\n", pc);
        if (getenv("VS2_SPIN_TRACE")) {          // host call chain, resolve with tools/spin_trace.py
            void* fr[12];
            const int n = backtrace(fr, 12);
            Dl_info di;
            std::fprintf(stderr, "[timing]   stack");
            for (int i = 1; i < n; ++i)
                if (dladdr(fr[i], &di))
                    std::fprintf(stderr, " %lx", (unsigned long)((char*)fr[i] - (char*)di.dli_fbase));
            std::fprintf(stderr, "\n");
        }
    }
    hw_idle();
}

uint64_t g_interruptsTaken = 0;     // read by the rewrite checker
extern uint64_t g_hwOpaqueAccesses;   // src/hw/mem.cpp

void rc_events(Sh4Ctx* c, uint32_t resumePc) {
    if (g_quit) {
        frontend_shutdown();
        std::exit(0);
    }
    if (g_rcSpin >= g_rcSpinLimit) {
        // g_rcSpinLimit back-edges since the last check: if no time passed in
        // between (no idle point, no hardware access) the loop can only be
        // waiting for an interrupt - let time pass.
        static uint64_t lastCycles = ~0ull;
        if (c->cycles == lastCycles) rc_spin_idle(resumePc);
        lastCycles = c->cycles;
        g_rcSpin = 0;
    }
    if (c->cycles >= g_rcNextEvent) {
        // Hardware time caught up with an event. If that raises an interrupt request the code since the last
        // check cannot be replayed by the rewrite checker: the event will not happen a second time.
        const auto pendingBefore = c->pendingIrq;
        hw_advance(0);
        g_rcNextEvent = c->cycles + 2000;
        if (c->pendingIrq != pendingBefore) ++g_hwOpaqueAccesses;
    }
    if (!c->pendingIrq) return;
    // interrupts are taken only right after an idle point (see rc_runtime.h)
    // Raised by hardware outside a window: stays pending in the interrupt
    // controller and is looked at again when the next window opens.
    if (!g_irqWindow) {
        c->pendingIrq = 0;
        return;
    }
    g_irqWindow = false;
    c->pendingIrq = 0;
    if (c->sr_rest & SR_BL) return;
    uint32_t ev = 0;
    const int lvl = irq_pending_level(&ev);
    if (lvl == 0 || lvl <= (int)((c->sr_rest >> 4) & 15)) return;
    ++g_interruptsTaken;
    sh4_raise_exception(c, 0x600, ev, resumePc);
    const uint32_t vec = c->pc;
    if (RcFunc f = lookup(vec))
        f(c);
    else
        fallback(c, vec, resumePc);
    if ((c->pc & 0x1FFFFFFF) != (resumePc & 0x1FFFFFFF)) rc_ret_mismatch(c, resumePc, vec);
}

void rc_idle_point(Sh4Ctx* c, uint32_t resumePc) {
    hw_idle();                    // let time pass to the next scanline or hardware event
    rc_events(c, resumePc);       // ... and take the interrupt that may have become due
}

void rc_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc) {
    sh4_trapa(c, imm, pc);
    const uint32_t vec = c->pc;
    if (RcFunc f = lookup(vec))
        f(c);
    else
        fallback(c, vec, pc + 2);
}

void rc_run(uint32_t entry) {
    Sh4Ctx* c = &g_cpu;
    c->pr = 0xFFFFFFF0u;
    rc_jump(c, entry);
    std::fprintf(stderr, "[rc] entry function returned (pc=%08x)\n", c->pc);
}

}  // namespace vs2
