// SH-4 cache maintenance through the memory-mapped cache address arrays (P4): one 32-bit entry per 32-byte line,
// whose low bits are the line's valid (V, bit 0) and - for the operand cache - dirty (U, bit 1) flags. Writing an
// entry with those bits clear invalidates the line without writing it back.
//
// The clearing loops keep the originals' back-edge safe points (loop_back_edge), and all interrupts are masked
// meanwhile at the same SR reads and writes as in the originals.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCacheControl = 0xFF00001C;        // CCR
constexpr uint32_t kOperandAddressArray = 0xF4000000;
constexpr uint32_t kInstructionAddressArray = 0xF0000000;
constexpr uint32_t kLineBytes = 32;
constexpr uint32_t kAllMasked = 15;

}  // namespace

// cpu_invalidate_operand_cache: invalidates the whole operand cache with all interrupts masked by writing 0 to every
// entry of its address array: all 16 KB of entries normally, or - with half of the cache used as on-chip RAM
// (CCR.ORA) - only the two quarters still caching (entries 0..4 KB and 8..12 KB). The original runs the clearing
// from the P2 (uncached) mirror of its own code; that only changes where its instructions are fetched from.
void cpu_invalidate_operand_cache() {
    constexpr uint32_t kOnChipRamShift = 5;   // CCR.ORA
    constexpr uint32_t kWholeArray = 0x4000, kRamModeFirstEnd = 0x1000;
    constexpr uint32_t kRamModeSecondBegin = 0x2000, kRamModeSecondEnd = 0x3000;
    constexpr uint32_t kFrameBytes = 4;       // the saved level
    GuestFrame frame(kFrameBytes);
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kAllMasked);
    const auto clear_entries = [](uint32_t begin, uint32_t end, uint32_t loopHead) {
        uint32_t offset = begin;
        for (;;) {
            store<uint32_t>(kOperandAddressArray | offset, 0);
            offset += kLineBytes;
            if (offset >= end) break;
            loop_back_edge(loopHead);
        }
    };
    if (((load<uint32_t>(kCacheControl) >> kOnChipRamShift) & 1) == 1) {
        clear_entries(0, kRamModeFirstEnd, 0x0C051F4C);
        clear_entries(kRamModeSecondBegin, kRamModeSecondEnd, 0x0C051F5C);
    } else {
        clear_entries(0, kWholeArray, 0x0C051F70);
    }
    set_interrupt_mask(savedLevel);
}

// sys_cache_invalidate_arrays: with all interrupts masked, invalidates the parts of the caches selected by `which`:
// bits 0-3 each select a 4 KB quarter of the operand-cache address array (V and U cleared in every entry), bits 4
// and 5 the two halves of the instruction-cache address array (V cleared). Each entry is read, masked and written
// back. The caller's whole SR is restored at the end.
void sys_cache_invalidate_arrays(uint32_t which) {
    constexpr uint32_t kQuarterBytes = 0x1000;
    constexpr uint32_t kOperandKeep = ~3u;       // clear U and V
    constexpr uint32_t kInstructionKeep = ~1u;   // clear V
    struct Region {
        uint32_t bit, begin, keep, loopHead;
    };
    constexpr Region kRegions[] = {
        {0x01, kOperandAddressArray + 0 * kQuarterBytes, kOperandKeep, 0x0C0225C8},
        {0x02, kOperandAddressArray + 1 * kQuarterBytes, kOperandKeep, 0x0C0225DE},
        {0x04, kOperandAddressArray + 2 * kQuarterBytes, kOperandKeep, 0x0C0225F4},
        {0x08, kOperandAddressArray + 3 * kQuarterBytes, kOperandKeep, 0x0C02260A},
        {0x10, kInstructionAddressArray + 0 * kQuarterBytes, kInstructionKeep, 0x0C022622},
        {0x20, kInstructionAddressArray + 1 * kQuarterBytes, kInstructionKeep, 0x0C022638},
    };
    const uint32_t savedSr = get_sr(&g_cpu);
    set_sr(&g_cpu, savedSr | kInterruptMaskBits);
    for (const Region& region : kRegions) {
        if ((which & region.bit) == 0) continue;
        const uint32_t end = region.begin + kQuarterBytes;
        uint32_t entry = region.begin;
        for (;;) {
            store<uint32_t>(entry, load<uint32_t>(entry) & region.keep);
            entry += kLineBytes;
            if (entry >= end) break;
            loop_back_edge(region.loopHead);
        }
    }
    set_sr(&g_cpu, savedSr);
}

// The tails of cpu_cache_invalidate_range (0C051854), which jumps to them through its literal pool. They run in its
// frame - 8 bytes of locals (+0: the saved interrupt level as a halfword, +4: the cache's RAM-mode flag), then the
// caller's r12, r13, r14 - and take the range in r12 (start) and r13 (size); they are hand-written code bound at
// register level. The operand-cache entries whose tag falls in the range are invalidated with ocbi, which the
// port's caches (none) make a no-op; the address-array reads stay (hardware accesses).
namespace {

constexpr uint32_t kGuardedInvalidate = 0x0C0519FA;   // engine_irq_call_guarded
constexpr uint32_t kRestoreLevel = 0x0C051A64;        // engine_irq_restore_sr
constexpr uint32_t kTagMask = 0x1FFFFC00;
constexpr uint32_t kEntryIndexMask = 8191;
constexpr uint32_t kLineAddressMask = 0x1FFFFFE0;

// One pass over the operand-cache entries [first, end): every valid tag in [r4, r5] is invalidated; with r6 set
// (the array is half on-chip RAM) the pass stops at entry `stop`. `withIndex` adds the entry index and r12 to the
// tag (the second half's addresses). Returns false when it stopped at `stop`.
bool scan_entries(Sh4Ctx& cpu, uint32_t first, uint32_t end, uint32_t stop, bool withIndex, uint32_t loopHead) {
    uint32_t* const r = cpu.r;
    r[0] = first;
    r[8] = kOperandAddressArray;
    r[9] = kTagMask;
    r[10] = kEntryIndexMask;
    r[2] = end;
    r[3] = stop;
    for (;;) {
        cpu.t = r[2] > r[0];
        if (!cpu.t) return true;
        loop_back_edge(loopHead);
        r[1] = load<uint32_t>(r[0] | r[8]) & r[9];
        r[1] |= r[0];
        if (withIndex) {
            r[11] = r[0] & r[10];
            r[1] |= r[11];
            r[1] |= r[12];
        }
        cpu.t = r[4] > r[1];
        if (!cpu.t) cpu.t = r[1] > r[5];
        // (in range: ocbi @r1)
        cpu.t = r[6] == 0;
        if (!cpu.t) {
            cpu.t = r[0] == r[3];
            if (cpu.t) return false;
        }
        r[0] += kLineBytes;
    }
}

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    store<uint32_t>(cpu.r[15], value);
}

uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}

}  // namespace

// engine_irq_disable_store_sr: masks interrupts (saving the level in the frame), reads the cache configuration and
// scans the first half of the operand-cache entries for the range; then either jumps on to the second half
// (engine_irq_call_guarded, when the cache is not half RAM) or restores the level.
ExitsThroughPc invalidate_range_lines(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = interrupt_mask();
    r[3] = 0xFFFFFF0F;
    store<uint16_t>(r[15], static_cast<uint16_t>(r[0]));
    r[0] = set_interrupt_mask(kAllMasked);
    r[0] = 0x0C0518E8;  // continues in the uncached mirror
    r[1] = 0xAC0518E8;
    r[2] = kCacheControl;
    r[12] += r[13];
    r[1] = static_cast<uint32_t>(-7);
    r[3] = kLineAddressMask;
    r[4] = load<uint32_t>(kCacheControl);
    r[5] = 1;
    r[12] -= 1;
    r[13] = r[4] >> 5;
    r[4] = (r[4] >> 7) & r[5];
    store<uint32_t>(r[15] + 4, r[4]);
    r[12] &= r[3];
    r[4] = r[14];
    r[13] &= r[5];
    r[5] = r[12];
    r[6] = r[13];
    push(cpu, r[10]);
    push(cpu, r[9]);
    push(cpu, r[8]);
    scan_entries(cpu, 0, 8192, 4064, false, 0x0C05194C);
    r[8] = pop(cpu);
    r[9] = pop(cpu);
    r[10] = pop(cpu);
    r[3] = load<uint32_t>(r[15] + 4);
    cpu.t = r[3] == 0;
    if (cpu.t) {
        r[3] = kGuardedInvalidate;
        jump_game(kGuardedInvalidate);
        return {};
    }
    r[4] = r[14];
    r[5] = r[12];
    r[6] = r[13];
    push(cpu, r[11]);
    push(cpu, r[10]);
    push(cpu, r[9]);
    push(cpu, r[8]);
    scan_entries(cpu, 8192, 16384, 12256, true, 0x0C0519C0);
    for (int reg = 8; reg <= 11; ++reg) r[reg] = pop(cpu);
    r[2] = kRestoreLevel;
    jump_game(kRestoreLevel);
    return {};
}

// engine_irq_call_guarded: scans the second half of the operand-cache entries, then restores the interrupt level
// saved in the frame and returns from cpu_cache_invalidate_range (its frame, then r12, r13, r14).
void invalidate_range_lines_upper(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[4] = r[14];
    r[5] = r[12];
    r[6] = r[13];
    push(cpu, r[11]);
    push(cpu, r[10]);
    push(cpu, r[9]);
    push(cpu, r[8]);
    scan_entries(cpu, 8192, 16384, 12256, false, 0x0C051A38);
    for (int reg = 8; reg <= 11; ++reg) r[reg] = pop(cpu);
    r[0] = load<uint16_t>(r[15]);
    r[2] = 0xFFFFFF0F;
    r[0] = set_interrupt_mask(r[0]);
    r[3] = get_sr(&cpu) & r[2];
    r[15] += 8;
    r[12] = pop(cpu);
    r[13] = pop(cpu);
    r[14] = pop(cpu);
}

// cpu_cache_invalidate_range @0C051854 (r4 = start, r5 = size): invalidates the operand-cache lines of the range.
// It pushes r14, r13 and r12 and 8 bytes of locals (the frame the tails above run in) and keeps start and size in
// r12 and r13. An empty range just leaves through the frame release (engine_pop_two_regs_tail). A range of 0x30000
// bytes or more goes through the cache's address arrays (engine_irq_disable_store_sr); a smaller one is invalidated
// line by line with ocbi - a no-op on this port - from the 32-byte line holding the start, ((start & 31) + size + 31)
// / 32 lines, and then leaves the same way.
ExitsThroughPc cpu_cache_invalidate_range(Sh4Ctx& cpu) {
    constexpr uint32_t kPopTail = 0x0C051A78;            // engine_pop_two_regs_tail
    constexpr uint32_t kArrayInvalidate = 0x0C0518BA;    // engine_irq_disable_store_sr
    constexpr uint32_t kWholeCacheBytes = 0x00030000;
    constexpr uint32_t kLineMask = 0x1FFFFFE0;
    constexpr uint32_t kLoopHead = 0x0C0518AC;
    uint32_t* const r = cpu.r;
    push(cpu, r[14]);
    push(cpu, r[13]);
    push(cpu, r[12]);
    r[15] += static_cast<uint32_t>(-8);
    r[13] = r[5];
    cpu.t = (r[13] & r[13]) == 0;
    r[12] = r[4];
    if (cpu.t) {
        r[3] = kPopTail;
        jump_game(kPopTail);
        return {};
    }
    r[2] = kWholeCacheBytes;
    r[14] = kLineMask;
    cpu.t = r[13] >= r[2];
    r[14] &= r[12];
    if (cpu.t) {
        r[3] = kArrayInvalidate;
        jump_game(kArrayInvalidate);
        return {};
    }
    r[5] = 31;
    r[4] = r[14];
    r[5] &= r[12];
    r[5] += r[13];
    r[5] += 31;
    r[5] >>= 2;
    r[5] >>= 2;
    cpu.t = r[5] & 1;
    r[5] >>= 1;
    for (;;) {   // ocbi @r4
        r[5] -= 1;
        cpu.t = r[5] == 0;
        r[4] += kLineBytes;
        if (cpu.t) break;
        loop_back_edge(kLoopHead);
    }
    r[2] = kPopTail;
    jump_game(kPopTail);
    return {};
}

// engine_pop_two_regs_tail: releases cpu_cache_invalidate_range's frame and returns from it.
void pop_range_frame(Sh4Ctx& cpu) {
    cpu.r[15] += 8;
    cpu.r[12] = pop(cpu);
    cpu.r[13] = pop(cpu);
    cpu.r[14] = pop(cpu);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051854, cpu_cache_invalidate_range, game::engine::cpu_cache_invalidate_range)
VS2_GAME_FUNCTION(0x0C0518BA, engine_irq_disable_store_sr, game::engine::invalidate_range_lines)
VS2_GAME_FUNCTION(0x0C0519FA, engine_irq_call_guarded, game::engine::invalidate_range_lines_upper)
VS2_GAME_FUNCTION(0x0C051A78, engine_pop_two_regs_tail, game::engine::pop_range_frame)
VS2_GAME_FUNCTION(0x0C051F08, cpu_invalidate_operand_cache, game::engine::cpu_invalidate_operand_cache)
VS2_GAME_FUNCTION(0x0C0225B4, sys_cache_invalidate_arrays, game::engine::sys_cache_invalidate_arrays)
