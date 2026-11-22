// Start-up of the VMU file-system layer.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kHandlerBlock = 0x0C1B4950;       // 20 bytes
constexpr uint32_t kHandlerBlockBytes = 20;
constexpr uint32_t kPortRecordsBytes = 2624;
constexpr uint32_t kMountedFlags = 0x0C1B53A8;       // word per slot
constexpr uint32_t kPresentCount = 0x0C1B9870;       // word: number of set bits in the slot mask
constexpr uint32_t kWorkEntryCount = 0x0C1B9868;     // word
constexpr uint32_t kWorkCursor = 0x0C1B986C;         // word
constexpr uint32_t kWorkEntries = 0x0C1B9628;        // 72-byte entries
constexpr uint32_t kWorkEntryBytes = 72;
constexpr uint32_t kInitialEntryCount = 8;
constexpr uint32_t kActiveIndexReset = 10;

constexpr uint32_t kSetMemory = 0x0C03CE68;          // (destination, value, bytes)
constexpr uint32_t kSetModeHandlers = 0x0C032D98;    // (mode)
constexpr uint32_t kInitWorkBuffers = 0x0C032EF8;    // (arg, slot mask, count)
constexpr uint32_t kInitWorkNew = 0x0C032EBC;        // (arg, slot mask, count)
constexpr uint32_t kSetActiveIndex = 0x0C0324E0;
constexpr uint32_t kClearWriteHook = 0x0C03ED20;   // io_clear_write_hook()
constexpr uint32_t kHandlerFlagOffset = 8;           // word of the handler block: 0 with a count, 1 without

constexpr uint32_t kSlotCount = 8;

}  // namespace

// Resets the handler block, port records and mounted flags, counts the slots in `slot_mask`, initialises
// the work buffers (the old way when `count` is nonzero, the new way otherwise) and clears the work entries.
// Returns 0.
uint32_t init_handler_table(uint32_t argument, uint32_t slot_mask, uint32_t count) {
    GuestFrame frame(32);  // six saved registers, the return address and the spilled argument
    store<uint32_t>(frame[0], argument);
    store<uint32_t>(kModeBlockPointer, kHandlerBlock);
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) store<uint32_t>(kMountedFlags + slot * 4, 0);
    call_game<uint32_t>(kSetMemory, kHandlerBlock, 0u, kHandlerBlockBytes);
    call_game<uint32_t>(kSetMemory, kDriveRecords, 0u, kPortRecordsBytes);
    call_game<uint32_t>(kSetModeHandlers, 0u);

    store<uint32_t>(kPresentCount, 0);
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        if (slot_mask & (1u << slot)) store<uint32_t>(kPresentCount, load<uint32_t>(kPresentCount) + 1);
    }
    if (count != 0) {
        call_game<uint32_t>(kInitWorkBuffers, load<uint32_t>(frame[0]), slot_mask, count);
        store<uint32_t>(load<uint32_t>(kModeBlockPointer) + kHandlerFlagOffset, 0);
    } else {
        call_game<uint32_t>(kInitWorkNew, load<uint32_t>(frame[0]), slot_mask, count);
        store<uint32_t>(load<uint32_t>(kModeBlockPointer) + kHandlerFlagOffset, 1);
    }
    store<uint32_t>(kWorkEntryCount, kInitialEntryCount);
    store<uint32_t>(kWorkCursor, 0);
    call_game<uint32_t>(kSetActiveIndex, kActiveIndexReset);
    call_game<uint32_t>(kSetMemory, kWorkEntries, 0u, load<uint32_t>(kWorkEntryCount) * kWorkEntryBytes);
    call_game<uint32_t>(kClearWriteHook);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032DC6, vmu_init_handler_table, game::save::init_handler_table)
