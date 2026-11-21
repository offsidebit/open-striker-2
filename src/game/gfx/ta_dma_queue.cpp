// The queue of DMA transfers to the tile accelerator: two banks of eight 32-byte entries, each bank consumed in
// ring order. The interrupt path retires the running transfer and starts the next ready one.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kQueueEntries = 0x0C20F43C;   // two banks of eight entries
constexpr uint32_t kBankBytes = 256, kEntryBytes = 32;
constexpr uint32_t kBanks = 2, kEntriesPerBank = 8;
constexpr uint32_t kBankCursors = 0x0C20F648;    // next entry to start, one word per bank
constexpr uint32_t kRunningEntry = 0x0C20F650;   // entry index of the running transfer
constexpr uint32_t kRunningBank = 0x0C20F654;    // bank of the running transfer

// Entry state word (+24): bits 0-1 are the state; bits 2 and 4 select the DMA channel mode (see below).
constexpr uint32_t kStateMask = 3;
constexpr uint32_t kStateReady = 1, kStateRunning = 2;
constexpr uint32_t kOptionCycleSteal = 0x04, kOptionIncrementSource = 0x10;

class QueueEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t key() const { return load<uint32_t>(at(0)); }               // owner tag the waiters look for
    uint32_t source() const { return load<uint32_t>(at(4)); }            // source address in main RAM
    uint32_t destination() const { return load<uint32_t>(at(12)); }      // TA / texture memory address
    uint32_t length() const { return load<uint32_t>(at(20)); }           // bytes
    uint32_t state() const { return load<uint32_t>(at(24)); }
    void set_state(uint32_t value) const { store<uint32_t>(at(24), value); }
};

QueueEntry queue_entry(uint32_t bank, uint32_t index) {
    return QueueEntry(bank * kBankBytes + kQueueEntries + index * kEntryBytes);
}

}  // namespace

// Called when a transfer finishes: clears the running entry's state, then starts the first bank whose next entry
// is ready - programs SH-4 DMA channel 2 and the system bus channel-2 DMA for it, marks it running, records it as
// the running entry and advances that bank's cursor. Returns 1 when a transfer was started, else 0.
int32_t ta_dma_start_next() {
    constexpr uint32_t kDmaSource = 0xFFA00020, kDmaDestination = 0xFFA00024;   // DMAC SAR2 / DAR2
    constexpr uint32_t kDmaCount = 0xFFA00028, kDmaControl = 0xFFA0002C;        // DMAC DMATCR2 / CHCR2
    constexpr uint32_t kBusDmaAddress = 0xA05F6800, kBusDmaLength = 0xA05F6804, kBusDmaStart = 0xA05F6808;
    constexpr uint32_t kDestinationBias = 0xF0000000;
    constexpr uint32_t kTransferUnitShift = 5;              // 32-byte transfer units
    // CHCR2 values: enabled, 32-byte units, external request; burst mode unless the entry asks for cycle steal;
    // the source-increment bit (SM = 01) on request.
    constexpr uint32_t kControlCycleSteal = 0x241, kControlBurst = 0x2C1;
    constexpr uint32_t kControlIncrementSource = 0x1000;
    constexpr uint32_t kStart = 1;

    const QueueEntry running = queue_entry(load<uint32_t>(kRunningBank), load<uint32_t>(kRunningEntry));
    running.set_state(running.state() & ~kStateMask);

    for (uint32_t bank = 0; bank < kBanks; ++bank) {
        const uint32_t index = load<uint32_t>(kBankCursors + 4 * bank);
        if ((queue_entry(bank, index).state() & kStateMask) != kStateReady) continue;

        const QueueEntry entry = queue_entry(bank, index);
        entry.set_state((entry.state() & ~kStateMask) | kStateRunning);
        store<uint32_t>(kDmaSource, entry.source());
        store<uint32_t>(kDmaDestination, (entry.destination() + kDestinationBias) << 1);
        store<uint32_t>(kDmaCount, entry.length() >> kTransferUnitShift);
        uint32_t control = (entry.state() & kOptionCycleSteal) ? kControlCycleSteal : kControlBurst;
        if (entry.state() & kOptionIncrementSource) control |= kControlIncrementSource;
        store<uint32_t>(kDmaControl, control);
        store<uint32_t>(kBusDmaAddress, entry.destination());
        store<uint32_t>(kBusDmaLength, entry.length());
        store<uint32_t>(kBusDmaStart, kStart);

        store<uint32_t>(kRunningEntry, index);
        store<uint32_t>(kRunningBank, bank);
        const uint32_t cursor = kBankCursors + 4 * bank;
        store<uint32_t>(cursor, (load<uint32_t>(cursor) + 1) & (kEntriesPerBank - 1));
        return 1;
    }
    return 0;
}

// 1 when no queue entry tagged `key` is still ready or running (the waiters spin on this), else 0.
int32_t ta_dma_key_idle(uint32_t key) {
    for (uint32_t bank = 0; bank < kBanks; ++bank) {
        for (uint32_t index = 0; index < kEntriesPerBank; ++index) {
            const QueueEntry entry = queue_entry(bank, index);
            if (entry.key() == key && (entry.state() & kStateMask) != 0) return 0;
        }
    }
    return 1;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0548C0, ta_dma_start_next, game::gfx::ta_dma_start_next)
VS2_GAME_FUNCTION(0x0C0549F8, ta_dma_key_idle, game::gfx::ta_dma_key_idle)
