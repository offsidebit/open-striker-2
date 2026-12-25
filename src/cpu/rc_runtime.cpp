// Control flow of the game's code: which native function stands for an address, interrupt delivery, and what happens
// when a function nobody has rewritten is reached.
#include <algorithm>
#include <cstdlib>
#if __has_include(<execinfo.h>)
#include <dlfcn.h>
#include <execinfo.h>
#define VS2_HAS_BACKTRACE
#endif
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include "host.h"
#include "rc_runtime.h"

// Every VS2_GAME_FUNCTION and VS2_NATIVE_ENTRY leaves one RcEntry in a section of its own; these are its two ends.
#if defined(_WIN32)   // the linker sorts the parts of .rdata by name
[[gnu::used, gnu::section(".rdata$vs2_a"), gnu::aligned(16)]] static const vs2::RcEntry kEntriesBegin[1] = {};
[[gnu::used, gnu::section(".rdata$vs2_z"), gnu::aligned(16)]] static const vs2::RcEntry kEntriesEnd[1] = {};
#elif defined(__APPLE__)
extern const vs2::RcEntry kEntriesBegin[] __asm("section$start$__DATA$vs2_native");
extern const vs2::RcEntry kEntriesEnd[] __asm("section$end$__DATA$vs2_native");
#else
extern const vs2::RcEntry kEntriesBegin[] __asm("__start_vs2_native");
extern const vs2::RcEntry kEntriesEnd[] __asm("__stop_vs2_native");
#endif

namespace vs2 {

uint64_t g_rcNextEvent = 0;
int irq_pending_level(uint32_t* intevt);

// O(1) dispatch: a flat table over the code range, indexed by halfword address.
constexpr uint32_t kCodeLo = 0x0C000000, kCodeHi = 0x0C240000;

static RcFunc* build_dispatch() {
    RcFunc* const table = new RcFunc[(kCodeHi - kCodeLo) / 2]();
    const RcEntry *entry = kEntriesBegin, *end = kEntriesEnd;
    asm("" : "+r"(entry), "+r"(end));   // for the compiler these are two unrelated arrays, which never meet
    for (; entry != end; ++entry) {
        if (!entry->fn) continue;   // the marker of the beginning
        const uint32_t address = entry->addr & 0x1FFFFFFF;
        if (address < kCodeLo || address >= kCodeHi) sh4_fatal("native function outside the code range", address);
        RcFunc& slot = table[(address - kCodeLo) / 2];
        if (slot) sh4_fatal("two native functions for one address", address);
        slot = entry->fn;
    }
    return table;
}

RcFunc rc_native(uint32_t address) {
    static RcFunc* const table = build_dispatch();
    address &= 0x1FFFFFFF;
    return address >= kCodeLo && address < kCodeHi ? table[(address - kCodeLo) / 2] : nullptr;
}

// A function without a rewrite is about to run from the original code: say so once, and record its address.
static void not_migrated(uint32_t address, uint32_t caller) {
    static std::unordered_set<uint32_t> seen;
    address &= 0x1FFFFFFF;
    if (!seen.insert(address).second) return;
    static const bool strict = getenv("VS2_MIGRATE_STRICT") != nullptr;
    std::fprintf(stderr, "[migrate] not migrated: %08x (called from %08x)\n", address, caller);
    std::string path = getenv("VS2_MIGRATE_LOG")
                           ? getenv("VS2_MIGRATE_LOG")
                           : host::data_dir() + "/not_migrated.txt";
    if (FILE* f = std::fopen(path.c_str(), "a")) {
        std::fprintf(f, "%08x called-from %08x\n", address, caller);
        std::fclose(f);
    }
    if (strict) {
        std::fflush(stderr);
        std::_Exit(3);
    }
}

// Runs the function at `address`: its rewrite or, where there is none, the original.
static void run_function(Sh4Ctx* c, uint32_t address) {
    if (const RcFunc native = rc_native(address)) return native(c);
    if (!g_trialCall) not_migrated(address, c->pr);
    run_original(c, address);
}

void rc_call(Sh4Ctx* c, uint32_t target, uint32_t ret) {
    if (bios_is_hle(target)) {
        bios_call(c, target);
        c->pc = c->pr;
        return;
    }
    run_function(c, target);
    RC_RET(c, ret, target);
}

void rc_jump(Sh4Ctx* c, uint32_t target) {
    if (bios_is_hle(target)) {
        bios_call(c, target);
        c->pc = c->pr;
        return;
    }
    run_function(c, target);
}

// Control "returned" somewhere other than the call site (e.g. `lds rX,pr; rts`
// used as a jump). Trampoline: keep running from wherever control went until it
// comes back to the expected return address.
void rc_ret_mismatch(Sh4Ctx* c, uint32_t ret, uint32_t site) {
    trial_must_not("returns elsewhere");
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
        run_function(c, t);
    }
}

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
#ifdef VS2_HAS_BACKTRACE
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
#endif
    }
    hw_idle();
}

uint64_t g_interruptsTaken = 0;     // read by the rewrite checker
extern uint64_t g_hwOpaqueAccesses;   // src/hw/mem.cpp

void rc_events(Sh4Ctx* c, uint32_t resumePc) {
    if (g_trialCall) {   // no time passes and nothing interrupts it
        if (g_rcSpin >= g_rcSpinLimit) trial_must_not("loops");
        c->pendingIrq = 0;
        g_rcNextEvent = ~0ull;
        return;
    }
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
    // Interrupts are taken only right after an idle point or a change of what masks them (see rc_runtime.h). Raised by
    // hardware outside a window, one stays pending in the interrupt controller and is looked at again when the next
    // window opens; the return from each opens it again, for the next one.
    while (c->pendingIrq) {
        c->pendingIrq = 0;
        if (!g_irqWindow) return;
        g_irqWindow = false;
        if (c->sr_rest & SR_BL) return;
        uint32_t ev = 0;
        const int lvl = irq_pending_level(&ev);
        if (lvl == 0 || lvl <= (int)((c->sr_rest >> 4) & 15)) return;
        ++g_interruptsTaken;
        sh4_raise_exception(c, 0x600, ev, resumePc);
        const uint32_t vec = c->pc;
        run_function(c, vec);
        if ((c->pc & 0x1FFFFFFF) != (resumePc & 0x1FFFFFFF)) rc_ret_mismatch(c, resumePc, vec);
    }
}

void rc_idle_point(Sh4Ctx* c, uint32_t resumePc) {
    hw_idle();                    // let time pass to the next scanline or hardware event
    rc_events(c, resumePc);       // ... and take the interrupt that may have become due
}

void rc_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc) {
    trial_must_not("traps");
    sh4_trapa(c, imm, pc);
    run_function(c, c->pc);
}

void rc_run(uint32_t entry) {
    Sh4Ctx* c = &g_cpu;
    c->pr = 0xFFFFFFF0u;
    rc_jump(c, entry);
    std::fprintf(stderr, "[rc] entry function returned (pc=%08x)\n", c->pc);
}

}  // namespace vs2
