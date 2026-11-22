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

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051F08, cpu_invalidate_operand_cache, game::engine::cpu_invalidate_operand_cache)
VS2_GAME_FUNCTION(0x0C0225B4, sys_cache_invalidate_arrays, game::engine::sys_cache_invalidate_arrays)
