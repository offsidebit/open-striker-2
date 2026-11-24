// Short system routines that run with interrupts masked: they raise SR.IMASK, do their work and put the mask back.
//
// The status register is read and written with the same helpers the recompiled code uses, at the same points, so
// the interrupt state (and the window in which pending interrupts may be taken) changes exactly as in the original.
// Each mask change reads SR afresh and replaces only IMASK (bits 4-7), as the original's stc/and/or/ldc sequences do.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kAllMasked = 15, kTimerLevel = 14;

}  // namespace

// Rebuilds the callback list table (util_cb_table_init) at interrupt level 14, then restores the previous level.
void cb_table_init_masked() {
    constexpr uint32_t kCallbackTableInit = 0x0C021FD0;
    GuestFrame frame(8);   // return address and the saved level
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kTimerLevel);
    call_game(kCallbackTableInit);
    set_interrupt_mask(savedLevel);
}

// Switches the SH-4 caches to `mode` (the new CCR value) with all interrupts masked. The cache address arrays are
// cleared first according to the old CCR: selection 48 when the instruction cache is on (ICE), then 15 for an
// operand cache in copy-back mode or 5 in write-through mode (OCE/WT/CB as 1/129 or 33/161). Both caches are then
// invalidated (OCI | ICI) and CCR gets the new mode; the caller's whole SR is restored. The clearing routine is
// called through its uncached (P2) address, as the original does.
void sys_set_cache_mode(uint32_t mode) {
    constexpr uint32_t kCacheControl = 0xFF00001C;   // CCR
    constexpr uint32_t kInvalidateArrays = 0x0C0225B4 | 0xA0000000;   // sys_cache_invalidate_arrays(which)
    constexpr uint32_t kInstructionCacheOn = 0x100;
    constexpr uint32_t kOperandCacheBits = 0xA1;   // OCE | WT | CB
    constexpr uint32_t kCopyBack = 1, kCopyBackAlt = 129, kWriteThrough = 33, kWriteThroughAlt = 161;
    constexpr uint32_t kInstructionArrays = 48, kOperandArraysCopyBack = 15, kOperandArraysWriteThrough = 5;
    constexpr uint32_t kInvalidateBoth = 0x808;    // OCI | ICI
    GuestFrame frame(24);   // r11..r14, return address and the saved mode
    const uint32_t savedSr = get_sr(&g_cpu);
    set_sr(&g_cpu, savedSr | kInterruptMaskBits);
    const uint32_t current = load<uint32_t>(kCacheControl);
    if (current & kInstructionCacheOn) call_game(kInvalidateArrays, kInstructionArrays);
    switch (current & kOperandCacheBits) {
        case kCopyBack:
        case kCopyBackAlt: call_game(kInvalidateArrays, kOperandArraysCopyBack); break;
        case kWriteThrough:
        case kWriteThroughAlt: call_game(kInvalidateArrays, kOperandArraysWriteThrough); break;
        default: break;
    }
    store<uint32_t>(kCacheControl, kInvalidateBoth);
    store<uint32_t>(kCacheControl, mode);
    set_sr(&g_cpu, savedSr);
}

// Replaces the handler of exception code `code` in the handler table kept with the vector base (VBR + 0x200, one
// word per code step of 8) and returns the previous one. All interrupts are masked meanwhile and the whole SR is
// restored afterwards.
uint32_t irq_vector_swap(uint32_t code, uint32_t handler) {
    constexpr uint32_t kTableOffset = 0x200, kFirstCode = 0x200, kCodeStepShift = 3;
    const uint32_t savedSr = get_sr(&g_cpu);
    set_sr(&g_cpu, savedSr | kInterruptMaskBits);
    const uint32_t slot = g_cpu.vbr + ((code - kFirstCode) >> kCodeStepShift) + kTableOffset;
    const uint32_t previous = load<uint32_t>(slot);
    store<uint32_t>(slot, handler);
    set_sr(&g_cpu, savedSr);
    return previous;
}

// Restarts TMU channel 0 as a free-running counter: stopped, TOCR = 1, TCR0 = 2 (peripheral clock / 64, no
// interrupt), constant and counter at 0xFFFFFFFF, started again; records 1.28 microseconds per count at 0C1AC114.
// Runs at interrupt level 14 and leaves the mask at 0.
void timer_start_ch0() {
    constexpr uint32_t kTimerStart = 0xFFD80004;      // TSTR (byte)
    constexpr uint32_t kTimerOutput = 0xFFD80000;     // TOCR (byte)
    constexpr uint32_t kTimerControl0 = 0xFFD80010;   // TCR0 (halfword)
    constexpr uint32_t kTimerConstant0 = 0xFFD80008;  // TCOR0
    constexpr uint32_t kTimerCounter0 = 0xFFD8000C;   // TCNT0
    constexpr uint32_t kMicrosecondsPerCount = 0x0C1AC114;
    constexpr int8_t kChannel0 = 1;
    constexpr uint8_t kOutputControl = 1;
    constexpr uint16_t kClockDiv64 = 2;
    constexpr uint32_t kFullCount = 0xFFFFFFFF;
    constexpr float kCountMicroseconds = 0x1.47AE14p+0f;   // 1.28 (0x3FA3D70A)
    set_interrupt_mask(kTimerLevel);
    const int8_t running = load<int8_t>(kTimerStart);
    store<int8_t>(kTimerStart, static_cast<int8_t>(running & ~kChannel0));
    store<uint8_t>(kTimerOutput, kOutputControl);
    store<uint16_t>(kTimerControl0, kClockDiv64);
    store<uint32_t>(kTimerConstant0, kFullCount);
    store<uint32_t>(kTimerCounter0, kFullCount);
    store<int8_t>(kTimerStart, static_cast<int8_t>(running | kChannel0));
    store<float>(kMicrosecondsPerCount, kCountMicroseconds);
    set_interrupt_mask(0);
}

// With all interrupts masked: stores the pair (first, second) into 8-byte entry `index` of the table at
// `owner` + 564, or - when `first` is 0 - lets 0C049B78 clear that entry. Restores the previous level. (The
// original leaves the new SR in r0; no caller reads it.)
void sys_table_entry_set_masked(uint32_t owner, uint32_t index, uint32_t first, uint32_t second) {
    constexpr uint32_t kTable = 564, kEntryBytes = 8;
    constexpr uint32_t kClearEntry = 0x0C049B78;   // (owner, index)
    GuestFrame frame(12);   // return address and two locals
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kAllMasked);
    if (first != 0) {
        const uint32_t entry = owner + kTable + index * kEntryBytes;
        store<uint32_t>(entry, first);
        store<uint32_t>(entry + 4, second);
    } else {
        call_game(kClearEntry, owner, index);
    }
    set_interrupt_mask(savedLevel);
}

// Invalidates the instruction cache (CCR.ICI) with all interrupts masked; for `address` 0x80000000 also runs
// 0C05216C with `argument`. Afterwards restores the level and clears SR.BL.
void sys_icache_invalidate(uint32_t address, uint32_t argument) {
    constexpr uint32_t kCacheControl = 0xFF00001C;   // CCR
    constexpr uint32_t kInvalidateInstructions = 0x800;
    constexpr uint32_t kWholeCache = 0x80000000;
    constexpr uint32_t kRangeHelper = 0x0C05216C;
    GuestFrame frame(12);   // return address and two locals
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kAllMasked);
    store<uint32_t>(kCacheControl, load<uint32_t>(kCacheControl) | kInvalidateInstructions);
    if (address == kWholeCache) call_game(kRangeHelper, argument);
    set_interrupt_mask(savedLevel);
    set_sr(&g_cpu, get_sr(&g_cpu) & ~SR_BL);
}


// irq_dispatch_holly_status_to_callback_lists @0C022184: the body of the Holly interrupt dispatch. It samples the
// event code register (INTEVT) into 0C1AA940, raises the interrupt level to 14 and reads the normal, external and
// error status words of the Holly ASIC (A05F6900/04/08); for every status bit it finds set it runs the callback list
// of that source (util_cb_run_list): bits 0x1000..0x8000 of the normal status give lists 2..5, bits 0x10000, 0x20000
// and 0x40000 lists 6..8, and bits 1, 2, 4 and 8 of the external status lists 9..12. The error status is only read.
// It then restores the interrupt level, samples INTEVT again into 0C1AA944 and returns 0.
uint32_t irq_dispatch_holly_status() {
    constexpr uint32_t kEventCode = 0xFF100008;               // INTEVT
    constexpr uint32_t kEventBefore = 0x0C1AA940, kEventAfter = 0x0C1AA944;
    constexpr uint32_t kNormalStatus = 0xA05F6900, kExternalStatus = 0xA05F6904, kErrorStatus = 0xA05F6908;
    constexpr uint32_t kRunList = 0x0C021FFA;                 // util_cb_run_list(list)
    constexpr uint32_t kHandlerLevel = 14;
    struct Source {
        uint32_t bit, list;
    };
    constexpr Source kNormalSources[] = {{0x1000, 2},  {0x2000, 3},  {0x4000, 4},  {0x8000, 5},
                                         {0x10000, 6}, {0x20000, 7}, {0x40000, 8}};
    constexpr Source kExternalSources[] = {{1, 9}, {2, 10}, {4, 11}, {8, 12}};
    GuestFrame frame(16);   // r13, r14, return address and the saved level
    store<uint32_t>(kEventBefore, load<uint32_t>(kEventCode));
    store<uint32_t>(frame[0], interrupt_mask());
    set_interrupt_mask(kHandlerLevel);
    const uint32_t external = load<uint32_t>(kExternalStatus);
    const uint32_t normal = load<uint32_t>(kNormalStatus);
    (void)load<uint32_t>(kErrorStatus);
    for (const Source& source : kNormalSources) {
        if (normal & source.bit) call_game(kRunList, source.list);
    }
    for (const Source& source : kExternalSources) {
        if (external & source.bit) call_game(kRunList, source.list);
    }
    set_interrupt_mask(load<uint32_t>(frame[0]) & 15);
    store<uint32_t>(kEventAfter, load<uint32_t>(kEventCode));
    return 0;
}
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02249A, cb_table_init_masked, game::engine::cb_table_init_masked)
VS2_GAME_FUNCTION(0x0C02250C, sys_set_cache_mode, game::engine::sys_set_cache_mode)
VS2_GAME_FUNCTION(0x0C022730, irq_vector_swap, game::engine::irq_vector_swap)
VS2_GAME_FUNCTION(0x0C026730, timer_start_ch0, game::engine::timer_start_ch0)
VS2_GAME_FUNCTION(0x0C049C82, sys_table_entry_set_masked, game::engine::sys_table_entry_set_masked)
VS2_GAME_FUNCTION(0x0C0520FC, sys_icache_invalidate, game::engine::sys_icache_invalidate)
VS2_GAME_FUNCTION(0x0C022184, irq_dispatch_holly_status_to_callback_lists, game::engine::irq_dispatch_holly_status)
