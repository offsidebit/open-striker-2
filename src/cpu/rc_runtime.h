// Support code for the statically recompiled game (generated rc_part*.cpp).
#pragma once
#include "dc.h"

namespace vs2 {

typedef void (*RcFunc)(Sh4Ctx*);
struct RcEntry {
    uint32_t addr;
    RcFunc fn;
};
extern const RcEntry g_rcTable[];
extern const unsigned g_rcTableSize;
extern uint64_t g_rcNextEvent;
extern uint64_t g_interruptsTaken;   // interrupts delivered to the game so far
extern uint64_t g_taskSwitches;      // coroutine switches of the game's task scheduler

void rc_events(Sh4Ctx* c, uint32_t resumePc);
void rc_call(Sh4Ctx* c, uint32_t target, uint32_t ret);
void rc_jump(Sh4Ctx* c, uint32_t target);
void rc_ret_mismatch(Sh4Ctx* c, uint32_t ret, uint32_t site);
[[noreturn]] void rc_bad_slot(Sh4Ctx* c, uint32_t pc);
[[noreturn]] void rc_bad_op(Sh4Ctx* c, uint32_t pc);
void rc_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc);
[[noreturn]] void rc_fell_off_end(Sh4Ctx* c, uint32_t fn);
// A function the recompiler left out as unreachable ran after all: record its address as a seed and stop.
[[noreturn]] void rc_pruned(Sh4Ctx* c, uint32_t fn);

// Migration: a generated function that is not on the backlog (tools/recomp/migration_keep.txt) should not run: it is
// a function still to be rewritten. The first time one runs its address and name are recorded (rc_not_migrated) and
// it runs on; VS2_MIGRATE_STRICT=1 stops there instead.
void rc_not_migrated(Sh4Ctx* c, uint32_t fn, const char* name);
#define RC_NOT_MIGRATED(c, pc, name) rc_not_migrated(c, pc, name)

// g_callLog: declared in dc.h
void call_log(Sh4Ctx* c, uint32_t target);
#define RC_TCALL(c, t)                                                     \
    do {                                                                   \
        if (__builtin_expect(g_callLog != nullptr, 0)) call_log((c), (t)); \
    } while (0)
// Timing: the recompiled game runs on the synchronous model (docs/06,
// "Timing"). Game code runs in zero emulated time; time advances only at
// sync points - idle waits (src/port/idle.cpp, the video-status poll, SLEEP,
// the loops in tools/recomp/idle_loops.txt) and a fixed cost per
// hardware-register access - and interrupts are delivered only inside a
// window opened by an idle point or a change of the interrupt state. The
// result does not depend on how many instructions a function executes, so a
// function can be rewritten by hand as long as it has the same effects. A loop
// that spins on memory waiting for an interrupt is caught after
// g_rcSpinLimit back-edges without time advancing, treated as idle and
// reported.
#ifndef VS2_TIMING_SYNC
#error "the recompiled game runs on the synchronous timing model (VS2_TIMING_SYNC)"
#endif
extern uint32_t g_rcSpin, g_rcSpinLimit;      // limit: VS2_SPIN_LIMIT (default 4M back-edges)
#define RC_SPIN_TICK() (++g_rcSpin >= g_rcSpinLimit)

#define RC_CHECK(c, pc)                                                                                  \
    do {                                                                                                 \
        if (__builtin_expect((c)->pendingIrq | ((c)->cycles >= g_rcNextEvent), 0)) rc_events((c), (pc)); \
    } while (0)
#ifdef VS2_FPSCR_AUDIT
// Audit build: record the FPU mode (PR/SZ) each function is entered with and
// whether it returns in a different mode (validates the recompiler's static
// FPU-mode assumptions).
void rc_fpscr_note(uint32_t pc, uint32_t entryMode, uint32_t exitMode);
struct FpscrAudit {
    Sh4Ctx* c;
    uint32_t pc, m0;
    FpscrAudit(Sh4Ctx* c_, uint32_t p) : c(c_), pc(p), m0(c_->fpscr & (FPSCR_PR | FPSCR_SZ)) {}
    ~FpscrAudit() { rc_fpscr_note(pc, m0, c->fpscr & (FPSCR_PR | FPSCR_SZ)); }
};
#define RC_ENTER(c, pc)            \
    FpscrAudit fpscrAudit_(c, pc); \
    RC_CHECK(c, pc)
#else
#define RC_ENTER(c, pc) RC_CHECK(c, pc)
#endif
// Interrupt/timer safe point inside a recompiled function whose registers live
// in locals: flush them (SPILL) around the event handler and reload after.
#define RC_CHECK_L(pc)                                                                            \
    do {                                                                                          \
        if (__builtin_expect(c->pendingIrq | (c->cycles >= g_rcNextEvent) | RC_SPIN_TICK(), 0)) { \
            SPILL rc_events(c, (pc));                                                             \
            RELOAD                                                                                \
        }                                                                                         \
    } while (0)
// Back-edge of a loop listed in tools/recomp/idle_loops.txt: the game is
// waiting for an interrupt or a DMA, and this is where time passes.
#define RC_IDLE_L(pc)                 \
    do {                              \
        SPILL rc_idle_point(c, (pc)); \
        RELOAD                        \
    } while (0)
void rc_idle_point(Sh4Ctx* c, uint32_t resumePc);
#define RC_RET(c, ret, site)                                                            \
    do {                                                                                \
        if (__builtin_expect((c)->pc != (ret), 0)) rc_ret_mismatch((c), (ret), (site)); \
    } while (0)

}  // namespace vs2
