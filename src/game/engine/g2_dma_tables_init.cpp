// Start-up of the SDK's G2 DMA state (engine_init_hw_tables): a 276-byte block, 32-byte aligned at 0C1C0280 and
// pointed to by 0C18AB64, with the register base, four 52-byte channel entries from +4 and per-channel words, then
// the G2 bus protection range and the four channels' DMA-end interrupts.
//
// The original holds its constants in r8..r14 across its calls (r11/r12 the channel index and entry offset in the
// loop, then the interrupt handler and irq_enable_source); the rewrite keeps them there the same way and restores
// the caller's values on return.
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kStatePointer = 0x0C18AB64;
constexpr uint32_t kStateArea = 0x0C1C0283, kAlignMask = 0xFFFFFFE0;
constexpr uint32_t kStateBytes = 276;
constexpr uint32_t kRegisterBase = 0xA05F7800;   // the G2 DMA registers (SB_ADSTAG...)
constexpr uint32_t kEnabled = 212, kWord216 = 216;
constexpr uint32_t kChannelWordsA = 220, kChannelWordsB = 236, kChannelWordsC = 252;  // a word per channel
constexpr uint32_t kWord268 = 268, kWord272 = 272;
constexpr uint32_t kChannels = 4, kChannelBytes = 52, kFirstChannel = 4;
constexpr uint32_t kChannelState = 24, kChannelIdle = 3;
constexpr uint32_t kChannelHandle = 36;          // the interrupt handle irq_enable_source returns
constexpr uint32_t kBusyFlag = 0x0C1C0398;

constexpr uint32_t kProtectedFirst = 0x0C000000, kProtectedLast = 0x0CFFFFFF;  // system RAM
constexpr uint32_t kDmaEndEvents[kChannels] = {2656, 2688, 2720, 2752};       // interrupt codes 0xA60..0xAC0
constexpr uint32_t kChannelOffsets[kChannels] = {4, 56, 108, 4 + 156};
constexpr uint32_t kInterruptPriority = 96;

constexpr uint32_t kMemSetBytes = 0x0C03CE68;        // mem_set_bytes(dst, value, count)
constexpr uint32_t kEntryTableReset = 0x0C0435FC;    // entry_table_reset(channel)
constexpr uint32_t kSbG2aproSet = 0x0C0436C8;        // sb_g2apro_set(first, last)
constexpr uint32_t kIrqEnableSource = 0x0C0222D0;    // irq_enable_source(event, handler, priority, argument, @handle)
constexpr uint32_t kDmaEndHandler = 0x0C0435A4;      // math_tail_helper_37: the channels' DMA-end handler

// r8..r14 as the caller had them, put back on return (the original pops them).
class CalleeSavedRegisters {
public:
    CalleeSavedRegisters() {
        for (int i = 0; i < 7; ++i) saved_[i] = g_cpu.r[8 + i];
    }
    ~CalleeSavedRegisters() {
        for (int i = 0; i < 7; ++i) g_cpu.r[8 + i] = saved_[i];
    }
    CalleeSavedRegisters(const CalleeSavedRegisters&) = delete;
    CalleeSavedRegisters& operator=(const CalleeSavedRegisters&) = delete;

private:
    uint32_t saved_[7];
};

uint32_t state() { return load<uint32_t>(kStatePointer); }

// Clears one channel entry the way the original does: index at +0, then the words +40, +44, +48, +4 .. +20, the
// idle state at +24 and +28, +32 - every store re-reads the block pointer.
void clear_channel(uint32_t channel, uint32_t entryOffset) {
    constexpr uint32_t kZeroedFirst[] = {40, 44, 48, 4, 8, 12, 16, 20};
    store<uint32_t>(state() + kFirstChannel + entryOffset, channel);
    for (const uint32_t offset : kZeroedFirst) store<uint32_t>(state() + kFirstChannel + entryOffset + offset, 0);
    store<uint32_t>(state() + kFirstChannel + entryOffset + kChannelState, kChannelIdle);
    store<uint32_t>(state() + kFirstChannel + entryOffset + 28, 0);
    store<uint32_t>(state() + kFirstChannel + entryOffset + 32, 0);
}

uint32_t init_g2_dma_tables() {
    constexpr uint32_t kFrameBytes = 36;  // r14..r8, pr, then the channel being set up
    const CalleeSavedRegisters calleeSaved;
    GuestFrame frame(kFrameBytes);
    for (int reg = 14, offset = 32; reg >= 8; --reg, offset -= 4) store<uint32_t>(frame[offset], g_cpu.r[reg]);
    store<uint32_t>(frame[4], g_cpu.pr);

    const uint32_t block = kStateArea & kAlignMask;
    g_cpu.r[14] = kStatePointer;
    store<uint32_t>(kStatePointer, block);
    call_game(kMemSetBytes, block, 0u, kStateBytes);

    g_cpu.r[8] = kChannelBytes;
    g_cpu.r[9] = kChannels;
    g_cpu.r[10] = kChannelIdle;
    g_cpu.r[13] = 0;
    store<uint32_t>(state(), kRegisterBase);
    store<uint32_t>(state() + kEnabled, 1);
    store<uint32_t>(state() + kWord216, 0);
    for (uint32_t channel = 0;;) {
        const uint32_t entryOffset = multiply_32(kChannelBytes, channel);
        g_cpu.r[11] = channel;
        g_cpu.r[12] = entryOffset;
        clear_channel(channel, entryOffset);
        call_game(kEntryTableReset, state() + kFirstChannel + entryOffset);
        const uint32_t word = 4 * channel;
        ++channel;
        g_cpu.r[11] = channel;
        store<uint32_t>(state() + kChannelWordsA + word, 0);
        store<uint32_t>(state() + kChannelWordsC + word, 0);
        store<uint32_t>(state() + kChannelWordsB + word, 0);
        if (channel >= kChannels) break;
        loop_back_edge(0x0C03CEEC);
    }
    store<uint32_t>(state() + kWord268, 0);
    store<uint32_t>(state() + kWord272, 0);
    call_game(kSbG2aproSet, kProtectedFirst, kProtectedLast);

    store<uint32_t>(state() + kEnabled, 1);
    g_cpu.r[11] = kDmaEndHandler;
    g_cpu.r[12] = kIrqEnableSource;
    for (uint32_t i = 0; i < kChannels; ++i) {
        const uint32_t channel = state() + kChannelOffsets[i];
        store<uint32_t>(frame[0], channel);
        const uint32_t handle = channel + kChannelHandle;
        const PushedWords pushed{handle};
        const uint32_t result = call_game<uint32_t>(kIrqEnableSource, kDmaEndEvents[i], kDmaEndHandler,
                                                    kInterruptPriority, load<uint32_t>(frame[0]));
        store<uint32_t>(handle, result);
    }
    store<uint32_t>(kBusyFlag, 0);
    return 0;
}

}  // namespace
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03CEA8, engine_init_hw_tables, game::engine::init_g2_dma_tables)
