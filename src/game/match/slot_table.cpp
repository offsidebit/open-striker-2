// The word table at 0C302CCC: slots that are free (0), reserved (-1) or hold a
// value taken from a small descriptor record.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSlotTable = 0x0C302CCC;
constexpr uint32_t kFree = 0;
constexpr uint32_t kReserved = 0xFFFFFFFF;

uint32_t slot_address(uint32_t slot) { return kSlotTable + 4 * slot; }

}  // namespace

// slot_table_insert: fills a free slot from `descriptor` and returns 1, or
// returns 0 when the slot is taken. With bit 0 of the descriptor's flags (+4)
// set the slot gets the descriptor's own address, otherwise its first word.
int32_t slot_table_insert(uint32_t slot, uint32_t descriptor) {
    constexpr uint32_t kStoreAddressFlag = 1;
    const uint32_t entry = slot_address(slot);
    // The original tests for "free" and then for "not reserved"; the second
    // test cannot fail once the first has passed.
    if (load<uint32_t>(entry) != kFree || load<uint32_t>(entry) == kReserved) return 0;
    if (load<uint32_t>(descriptor + 4) & kStoreAddressFlag) {
        store<uint32_t>(entry, descriptor);
    } else {
        store<uint32_t>(entry, load<uint32_t>(descriptor));
    }
    return 1;
}

// slot_table_clear: frees a slot unless it is already free or reserved.
void slot_table_clear(uint32_t slot) {
    const uint32_t entry = slot_address(slot);
    const uint32_t value = load<uint32_t>(entry);
    if (value != kFree && value != kReserved) store<uint32_t>(entry, kFree);
}

// A block of consecutive slots is described by a record with its count
// (u16 +0x0C) and a pointer (+0x10) to one descriptor pointer per slot.
constexpr uint32_t kBlockCount = 0x0C, kBlockDescriptors = 0x10;
constexpr uint32_t kSlotTableInsert = 0x0C1158B8, kSlotTableClear = 0x0C1158E6;

// slot_table_clear_range: clears the block's slots from `first` on (the
// count is re-read each step, as the original does).
void slot_table_clear_range(uint32_t block, uint32_t first) {
    // Saved r11..r13, pr and a local (the next slot).
    GuestFrame frame(20);
    uint32_t slot = first;
    for (int32_t i = 0; i < static_cast<int32_t>(load<uint16_t>(block + kBlockCount)); ++i) {
        store<uint32_t>(frame[0], slot + 1);
        call_game(kSlotTableClear, slot);
        slot = load<uint32_t>(frame[0]);
    }
}

// slot_table_insert_range: inserts the block's descriptors into the slots
// from `first` on.
void slot_table_insert_range(uint32_t block, uint32_t first) {
    // Saved r10..r13, pr and a local (`first`).
    GuestFrame frame(24);
    store<uint32_t>(frame[0], first);
    const uint32_t descriptors = load<uint32_t>(block + kBlockDescriptors);
    for (int32_t i = 0; i < static_cast<int32_t>(load<uint16_t>(block + kBlockCount)); ++i) {
        call_game<int32_t>(kSlotTableInsert, first + static_cast<uint32_t>(i),
                           load<uint32_t>(descriptors + 4 * static_cast<uint32_t>(i)));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C1158B8, slot_table_insert, game::match::slot_table_insert)
VS2_GAME_FUNCTION(0x0C1158E6, slot_table_clear, game::match::slot_table_clear)
VS2_GAME_FUNCTION(0x0C116684, slot_table_clear_range, game::match::slot_table_clear_range)
VS2_GAME_FUNCTION(0x0C1168AC, slot_table_insert_range, game::match::slot_table_insert_range)
