// The shared exits of the hand-written cache purge routines (engine_irq_jump_if_nonzero and its siblings): they
// push r14, r13, r12, open an 8-byte frame and leave by jumping (`jmp`) to one of these tails, which drop the
// frame, pop the three registers and return to the routine's caller. Register-level: they run on the stack the
// routine left.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kFrameBytes = 8;

// add #8,r15 ; mov.l @r15+,r12 ; mov.l @r15+,r13 ; rts ; mov.l @r15+,r14
void pop_frame_and_saved_registers(Sh4Ctx& cpu) {
    uint32_t sp = cpu.r[15] + kFrameBytes;
    cpu.r[12] = load<uint32_t>(sp);
    sp += 4;
    cpu.r[13] = load<uint32_t>(sp);
    sp += 4;
    cpu.r[14] = load<uint32_t>(sp);
    cpu.r[15] = sp + 4;
}

}  // namespace

// engine_pop_two_regs_tail_mode1 @0C051C9C: the exit of engine_irq_jump_if_nonzero (0C051A82, cache purge).
void cache_purge_exit_a(Sh4Ctx& cpu) { pop_frame_and_saved_registers(cpu); }

// engine_pop_two_regs_tail_mode2 @0C051EC0: the same exit for engine_irq_jump_if_nonzero_mode1 (0C051CA6).
void cache_purge_exit_b(Sh4Ctx& cpu) { pop_frame_and_saved_registers(cpu); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051C9C, engine_pop_two_regs_tail_mode1, game::engine::cache_purge_exit_a)
VS2_GAME_FUNCTION(0x0C051EC0, engine_pop_two_regs_tail_mode2, game::engine::cache_purge_exit_b)
