// The operand-cache purge (ocbp) and write-back (ocbwb) of an address range, and the shared start and end of the
// cache-maintenance routines next to them: the siblings of cpu_cache_invalidate_range (cache_maintenance.cpp).
//
// Each range routine pushes r14, r13 and r12 and 8 bytes of locals and keeps start and size in r12 and r13; an empty
// range leaves through its frame release (engine_pop_two_regs_tail_mode1/2), a range of 64 KB or more goes through
// the cache's address arrays (engine_irq_disable_store_sr_mode1/2, which mask interrupts and continue in the uncached
// mirror), and a smaller one is handled line by line - ocbp / ocbwb, no-ops on this port - before leaving the same
// way. They are hand-written code bound at register level.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kLineBytes = 32;
constexpr uint32_t kAllMasked = 15;
constexpr uint32_t kLevelKeepMask = 0xFFFFFF0F;   // SR without IMASK
constexpr uint32_t kUncachedMirror = 0xA0000000;  // P2

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}

uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}

struct RangeRoutine {
    uint32_t popTail;        // engine_pop_two_regs_tail_modeN
    uint32_t arrayRoutine;   // engine_irq_disable_store_sr_modeN
    uint32_t loopHead;       // the per-line loop's back-edge target
};

// The common body: (r4 = start, r5 = size).
ExitsThroughPc range_lines(Sh4Ctx& cpu, const RangeRoutine& routine) {
    constexpr uint32_t kArraySize = 0x00010000;
    constexpr uint32_t kLineMask = 0x1FFFFFE0;
    uint32_t* const r = cpu.r;
    push(cpu, r[14]);
    push(cpu, r[13]);
    push(cpu, r[12]);
    r[15] += static_cast<uint32_t>(-8);
    r[13] = r[5];
    cpu.t = r[13] == 0;
    r[12] = r[4];
    if (cpu.t) {
        r[3] = routine.popTail;
        jump_game(routine.popTail);
        return {};
    }
    r[2] = kArraySize;
    r[14] = kLineMask;
    cpu.t = r[13] >= r[2];
    r[14] &= r[12];
    if (cpu.t) {
        r[3] = routine.arrayRoutine;
        jump_game(routine.arrayRoutine);
        return {};
    }
    r[5] = 31;
    r[4] = r[14];
    r[5] &= r[12];
    r[5] += r[13];
    r[5] += 31;
    r[5] >>= 4;
    cpu.t = r[5] & 1;
    r[5] >>= 1;
    for (;;) {   // ocbp / ocbwb @r4
        r[5] -= 1;
        cpu.t = r[5] == 0;
        r[4] += kLineBytes;
        if (cpu.t) break;
        loop_back_edge(routine.loopHead);
    }
    r[2] = routine.popTail;
    jump_game(routine.popTail);
    return {};
}

// engine_irq_disable_store_sr_mode1/2: saves the interrupt level as a halfword at @r15 (the range routine's frame),
// masks all interrupts and continues at `continuation` in the uncached mirror.
ExitsThroughPc mask_and_continue_uncached(Sh4Ctx& cpu, uint32_t continuation) {
    uint32_t* const r = cpu.r;
    r[0] = interrupt_mask();
    r[3] = kLevelKeepMask;
    bus::store<uint16_t>(r[15], static_cast<uint16_t>(r[0]));
    r[0] = set_interrupt_mask(kAllMasked);
    r[0] = continuation;
    r[1] = kUncachedMirror | continuation;
    jump_game(r[1]);
    return {};
}

}  // namespace

// engine_irq_jump_if_nonzero (0C051A82): purges the operand-cache lines of the range (ocbp).
ExitsThroughPc cpu_cache_purge_range(Sh4Ctx& cpu) {
    return range_lines(cpu, RangeRoutine{0x0C051C9C, 0x0C051ADE, 0x0C051AD0});
}

// engine_irq_jump_if_nonzero_mode1 (0C051CA6): writes back the operand-cache lines of the range (ocbwb).
ExitsThroughPc cpu_cache_writeback_range(Sh4Ctx& cpu) {
    return range_lines(cpu, RangeRoutine{0x0C051EC0, 0x0C051D02, 0x0C051CF4});
}

ExitsThroughPc purge_range_masked(Sh4Ctx& cpu) { return mask_and_continue_uncached(cpu, 0x0C051B0C); }

ExitsThroughPc writeback_range_masked(Sh4Ctx& cpu) { return mask_and_continue_uncached(cpu, 0x0C051D30); }

// engine_irq_restore_sr: restores the interrupt level saved as a halfword at @r15 and returns from the range
// routine (its 8 bytes of locals, then r12, r13, r14).
void restore_level_and_return(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = bus::load<uint16_t>(r[15]);
    r[3] = get_sr(&cpu);
    r[2] = kLevelKeepMask;
    r[0] &= 15;
    r[3] &= r[2];
    r[0] = r[0] << 4 | r[3];
    set_sr(&cpu, r[0]);
    r[15] += 8;
    r[12] = pop(cpu);
    r[13] = pop(cpu);
    r[14] = pop(cpu);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051A82, engine_irq_jump_if_nonzero, game::engine::cpu_cache_purge_range)
VS2_GAME_FUNCTION(0x0C051CA6, engine_irq_jump_if_nonzero_mode1, game::engine::cpu_cache_writeback_range)
VS2_GAME_FUNCTION(0x0C051ADE, engine_irq_disable_store_sr_mode1, game::engine::purge_range_masked)
VS2_GAME_FUNCTION(0x0C051D02, engine_irq_disable_store_sr_mode2, game::engine::writeback_range_masked)
VS2_GAME_FUNCTION(0x0C051A64, engine_irq_restore_sr, game::engine::restore_level_and_return)
