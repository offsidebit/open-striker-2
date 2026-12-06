// One pass of the save-file scan of a memory card slot (save_entry_scan_step): waits until the slot's record is
// filled, collects the game's save files on the card (save_entry_scan) and counts the consecutive file numbers
// present.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kGetSlotRecord = 0x0C121F86;   // vmu_get_slot_record(slot) -> record
constexpr uint32_t kSlotResponds = 0x0C022A12;    // vmu_slot_responds_thunk(slot) -> nonzero when the slot answers
constexpr uint32_t kEntryScan = 0x0C121FCE;       // save_entry_scan(slot, base, &count, out) -> 0 when it ran to an end
constexpr uint32_t kFoundCount = 0x0C349F23;      // byte: number of save files found
constexpr uint32_t kSlotMask = 0x0C349F26;        // byte: one bit per slot
constexpr uint32_t kRecords = 0x0C349E36;         // 16-byte directory records read by the scan
constexpr uint32_t kFoundValues = 0x0C349ED6;     // bytes collected by the scan
constexpr uint32_t kRecordBytes = 16;
constexpr uint32_t kRecordDigit = 11;             // byte of a record: the file's number as an ASCII digit

}  // namespace

// Returns -1 when the slot stops answering while its record is still empty. Otherwise scans the card (clearing the
// slot's bit in the mask when the scan failed) and returns the length of the run of file numbers '0', '1', ...
// found among the records: each number is searched from the first record again.
int32_t save_entry_scan_step(uint32_t slotArgument) {
    GuestFrame frame(36);   // r13..r8, pr, the mask byte and the record pointer
    const uint32_t slot = slotArgument & 0xFF;
    store<uint8_t>(frame[0], static_cast<uint8_t>(~(1u << (slot & 31))));

    for (;;) {
        store<uint32_t>(frame[4], call_game<uint32_t>(kGetSlotRecord, slot));
        if (call_game<uint32_t>(kSlotResponds, slot) == 0) return -1;
        store<uint8_t>(kFoundCount, 0);
        if (load<int16_t>(load<uint32_t>(frame[4])) != 0) break;
        loop_back_edge(0x0C11DB40);
    }

    if (call_game<uint32_t>(kEntryScan, slot, kRecords, kFoundCount, kFoundValues) != 0)
        store<uint8_t>(kSlotMask, static_cast<uint8_t>(load<int8_t>(kSlotMask) & load<int8_t>(frame[0])));

    const int32_t found = load<int8_t>(kFoundCount);
    if (found == 0) return 0;
    uint32_t record = 0;
    int32_t run = 0;
    do {
        const uint32_t address = kRecords + (record & 0xFF) * kRecordBytes;
        if (load<int8_t>(address + kRecordDigit) == static_cast<int8_t>(run) + 48) {
            run += 1;
            record = 0;
        } else {
            record += 1;
        }
    } while (static_cast<int32_t>(record & 0xFF) < found);
    return run;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11DB1C, save_entry_scan_step, game::save::save_entry_scan_step)
