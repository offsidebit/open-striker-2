// The second halves of the operand-cache purge (ocbp) and write-back (ocbwb) through the cache's address array:
// the siblings of engine_irq_call_guarded / engine_irq_restore_sr (cache_maintenance.cpp) for the two range
// routines in cache_purge_writeback.cpp. The masked first half (the code at 0C051B0C / 0C051D30, run from the P2
// mirror) jumps here (`jmp` through its literal pool) when the cache is not half on-chip RAM, or straight to the
// level restore after its own second-half scan. They run in the range routine's frame - 8 bytes of locals (+0 the
// saved interrupt level as a halfword) and then its r12, r13, r14 - with the range in r12 (start) and r13 (size)
// and the line-aligned start in r14; hand-written code bound at register level.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kOperandAddressArray = 0xF4000000;
constexpr uint32_t kTagMask = 0x1FFFFC00;
constexpr uint32_t kEntryIndexMask = 8191;
constexpr uint32_t kSecondHalf = 8192, kArrayEnd = 16384, kRamModeStop = 12256;
constexpr uint32_t kLineBytes = 32;
constexpr uint32_t kLevelKeepMask = 0xFFFFFF0F;   // mov.w #-241: SR without IMASK

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}

uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}

// mov.w @r15,r0 ; stc sr,r3 ; extu.w r0,r0 ; mov.w #-241,r2 ; and #15,r0 ; shll2 ; and r2,r3 ; shll2 ; or r3,r0 ;
// ldc r0,sr ; add #8,r15 ; mov.l @r15+,r12 ; mov.l @r15+,r13 ; rts ; mov.l @r15+,r14
void restore_level_and_return(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = bus::load<uint16_t>(r[15]);
    r[3] = get_sr(&cpu);
    r[2] = kLevelKeepMask;
    r[0] &= 15;
    r[0] <<= 4;
    r[3] &= r[2];
    r[0] |= r[3];
    set_sr(&cpu, r[0]);
    r[15] += 8;
    r[12] = pop(cpu);
    r[13] = pop(cpu);
    r[14] = pop(cpu);
}

// The second half of the operand-cache entries (8192..16384): every valid tag in [r14, r12] gets the line
// operation (ocbp / ocbwb, no-ops on this port, whose caches are not emulated; the address-array reads stay). r6
// (= r13, the cache's RAM-mode flag as the first half left it) stops the scan at entry 12256 when set. Then the level is restored and the
// range routine returns.
void scan_second_half(Sh4Ctx& cpu, uint32_t loopHead) {
    uint32_t* const r = cpu.r;
    r[4] = r[14];
    r[5] = r[12];
    r[6] = r[13];
    push(cpu, r[11]);
    push(cpu, r[10]);
    push(cpu, r[9]);
    push(cpu, r[8]);
    r[0] = kSecondHalf;
    r[8] = kOperandAddressArray;
    r[9] = kTagMask;
    r[10] = kEntryIndexMask;
    r[2] = kArrayEnd;
    r[3] = kRamModeStop;
    for (;;) {
        cpu.t = r[2] > r[0];
        if (!cpu.t) break;
        loop_back_edge(loopHead);
        r[1] = bus::load<uint32_t>(r[0] | r[8]);
        r[1] &= r[9];
        r[1] |= r[0];
        cpu.t = r[4] > r[1];
        if (!cpu.t) cpu.t = r[1] > r[5];
        // (tag in range: ocbp / ocbwb @r1)
        cpu.t = r[6] == 0;
        if (!cpu.t) {
            cpu.t = r[3] == r[0];
            if (cpu.t) break;
        }
        r[0] += kLineBytes;
    }
    r[8] = pop(cpu);
    r[9] = pop(cpu);
    r[10] = pop(cpu);
    r[11] = pop(cpu);
    restore_level_and_return(cpu);
}

}  // namespace

// engine_irq_call_guarded_mode1 @0C051C1E: second half of the purge (ocbp), then engine_irq_restore_sr_mode1.
void purge_range_upper(Sh4Ctx& cpu) { scan_second_half(cpu, 0x0C051C5C); }

// engine_irq_restore_sr_mode1 @0C051C88: restores the purge routine's interrupt level and returns from it.
void purge_range_restore_level(Sh4Ctx& cpu) { restore_level_and_return(cpu); }

// engine_irq_call_guarded_mode2 @0C051E42: second half of the write-back (ocbwb), then engine_irq_restore_sr_mode2.
void writeback_range_upper(Sh4Ctx& cpu) { scan_second_half(cpu, 0x0C051E80); }

// engine_irq_restore_sr_mode2 @0C051EAC: the same restore for the write-back routine.
void writeback_range_restore_level(Sh4Ctx& cpu) { restore_level_and_return(cpu); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051C1E, engine_irq_call_guarded_mode1, game::engine::purge_range_upper)
VS2_GAME_FUNCTION(0x0C051C88, engine_irq_restore_sr_mode1, game::engine::purge_range_restore_level)
VS2_GAME_FUNCTION(0x0C051E42, engine_irq_call_guarded_mode2, game::engine::writeback_range_upper)
VS2_GAME_FUNCTION(0x0C051EAC, engine_irq_restore_sr_mode2, game::engine::writeback_range_restore_level)
