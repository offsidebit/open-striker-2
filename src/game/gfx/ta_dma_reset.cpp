// The V-blank handler's recovery from a tile accelerator list that took too long (pvr_vblank.cpp, kResetTaDma):
// stops the system-bus DMA channel 2 that feeds the TA, resets the TA around it, disables SH-4 DMA channel 2 and
// empties the TA DMA queue (ta_dma_queue.cpp). Hardware registers are written in the original's order.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Returns 0, as the original leaves in r0.
int32_t ta_dma_reset() {
    constexpr uint32_t kBusDmaStart = 0xA05F6808;   // SB_C2DST: reads non-zero while the transfer runs
    constexpr uint32_t kSoftReset = 0xA05F8008;     // SOFTRESET: bit 0 resets the TA
    constexpr uint32_t kResetTa = 1;
    constexpr uint32_t kDmaControl2 = 0xFFA0002C;   // CHCR2
    constexpr uint32_t kDmaEnableOff = ~1u;         // clears CHCR2.DE
    constexpr uint32_t kWriteCursors = 0x0C20F63C, kBankCursors = 0x0C20F648, kSequence = 0x0C20F644;
    constexpr uint32_t kRunningEntry = 0x0C20F650, kRunningBank = 0x0C20F654;
    constexpr uint32_t kIdle = 7;
    constexpr uint32_t kQueueEntries = 0x0C20F43C, kBankBytes = 256, kEntryBytes = 32, kEntryState = 24;
    constexpr uint32_t kSecondBankState = 8;
    constexpr uint32_t kWaitLoop = 0x0C0545F0, kQueueLoop = 0x0C054626;

    bus::store<uint32_t>(kBusDmaStart, 0);
    bus::store<uint32_t>(kSoftReset, kResetTa);
    bus::store<uint32_t>(kSoftReset, 0);
    while (bus::load<uint32_t>(kBusDmaStart) != 0) loop_back_edge(kWaitLoop);
    bus::store<uint32_t>(kDmaControl2, bus::load<uint32_t>(kDmaControl2) & kDmaEnableOff);
    bus::store<uint32_t>(kSoftReset, kResetTa);
    bus::store<uint32_t>(kSoftReset, 0);
    bus::store<uint32_t>(kWriteCursors, 0);
    bus::store<uint32_t>(kWriteCursors + 4, 0);
    bus::store<uint32_t>(kBankCursors, 0);
    bus::store<uint32_t>(kBankCursors + 4, 0);
    bus::store<uint32_t>(kSequence, 0);
    bus::store<uint32_t>(kRunningEntry, kIdle);
    bus::store<uint32_t>(kRunningBank, kIdle);
    for (uint32_t entry = 0;;) {
        const uint32_t first = kQueueEntries + entry;
        entry += kEntryBytes;
        bus::store<uint32_t>(first + kEntryState, 0);
        bus::store<uint32_t>(first + kBankBytes + kEntryState, kSecondBankState);
        if (entry >= kBankBytes) break;
        loop_back_edge(kQueueLoop);
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0545E2, sdk_vblank_clear_flags, game::gfx::ta_dma_reset)
