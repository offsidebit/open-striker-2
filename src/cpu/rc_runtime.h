// How the game's functions call each other: by address, through the native function bound to it (src/game/abi.h), or
// through the original code where nobody has rewritten the function (original.cpp).
#pragma once
#include "dc.h"

namespace vs2 {

typedef void (*RcFunc)(Sh4Ctx*);
struct RcEntry {
    uint32_t addr;
    RcFunc fn;
};
extern uint64_t g_rcNextEvent;
extern uint64_t g_interruptsTaken;   // interrupts delivered to the game so far
extern uint64_t g_taskSwitches;      // coroutine switches of the game's task scheduler

// Binds a native function to a game address: every call of that address by the game runs it.
#if defined(_WIN32)
#define VS2_ENTRY_SECTION ".rdata$vs2_m"
#elif defined(__APPLE__)
#define VS2_ENTRY_SECTION "__DATA,vs2_native"
#else
#define VS2_ENTRY_SECTION "vs2_native"
#endif
#define VS2_NATIVE_ENTRY(address, symbol) \
    [[gnu::used, gnu::section(VS2_ENTRY_SECTION), gnu::aligned(8)]] static const ::vs2::RcEntry symbol##_entry = {address, symbol};

RcFunc rc_native(uint32_t address);   // the native function bound to an address, or null
void run_original(Sh4Ctx* c, uint32_t address);   // the original SH-4 function, from the program image (original.cpp)

void rc_events(Sh4Ctx* c, uint32_t resumePc);
void rc_call(Sh4Ctx* c, uint32_t target, uint32_t ret);
void rc_jump(Sh4Ctx* c, uint32_t target);
void rc_ret_mismatch(Sh4Ctx* c, uint32_t ret, uint32_t site);
void rc_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc);

// g_callLog: declared in dc.h
void call_log(Sh4Ctx* c, uint32_t target);
#define RC_TCALL(c, t)                                                     \
    do {                                                                   \
        if (__builtin_expect(g_callLog != nullptr, 0)) call_log((c), (t)); \
    } while (0)
// Timing: the game runs on the synchronous model (docs/06,
// "Timing"). Game code runs in zero emulated time; time advances only at
// sync points - idle waits (src/port/idle.cpp, the video-status poll, SLEEP,
// wait_for_hardware in game/abi.h) - and interrupts are delivered only inside a
// window opened by an idle point or a change of the interrupt state. The
// result does not depend on how many instructions a function executes, nor on
// how often it touches the hardware. A loop of the original code
// that spins on memory waiting for an interrupt is caught after
// g_rcSpinLimit back-edges without time advancing, treated as idle and
// reported.
extern uint32_t g_rcSpin, g_rcSpinLimit;      // limit: VS2_SPIN_LIMIT (default 4M back-edges)
#define RC_SPIN_TICK() (++g_rcSpin >= g_rcSpinLimit)

#define RC_CHECK(c, pc)                                                                                  \
    do {                                                                                                 \
        if (__builtin_expect((c)->pendingIrq | ((c)->cycles >= g_rcNextEvent), 0)) rc_events((c), (pc)); \
    } while (0)
void rc_idle_point(Sh4Ctx* c, uint32_t resumePc);
#define RC_RET(c, ret, site)                                                            \
    do {                                                                                \
        if (__builtin_expect((c)->pc != (ret), 0)) rc_ret_mismatch((c), (ret), (site)); \
    } while (0)

}  // namespace vs2
