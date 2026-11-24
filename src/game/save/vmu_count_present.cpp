// Counting the memory cards that hold the game's file: a scan of the eight card slots that is also an idle loop
// (tools/recomp/idle_loops.txt): a slot whose record is not filled in yet is examined again, without moving on, until
// the maple service fills it in - emulated time passes at the loop's back-edge.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kScanIndex = 0x0C349F25;   // byte: slot being examined (the card service and the callees use it)
constexpr uint32_t kSlotCount = 8;
constexpr uint32_t kScanLoopHead = 0x0C11D84E;

constexpr uint32_t kGetSlotRecord = 0x0C121F86;   // vmu_get_slot_record(slot) -> 76-byte slot record
constexpr uint32_t kSlotResponds = 0x0C022A12;    // vmu_slot_responds_thunk(slot) -> nonzero when the card answers
constexpr uint32_t kFindFile = 0x0C1220D2;        // ta_guarded_call(slot, name) -> 0 found, -251 absent, else error

constexpr uint32_t kRecordReady = 0;        // u16 of the slot record: nonzero once the card service filled it in
constexpr uint32_t kRecordFreeBlocks = 58;  // u16 of the slot record
constexpr int32_t kFileAbsent = -251;

// Outcomes of one slot, best first. The status keeps the best outcome seen and the slot it was seen on.
constexpr uint8_t kFound = 0, kRoomForFile = 2, kNoRoom = 3, kCardError = 4, kNoCard = 5;

uint8_t scan_index() { return load<uint8_t>(kScanIndex); }

// Keeps `outcome` (and the slot being examined) if it is better than the status's.
void note_outcome(uint32_t status, uint8_t outcome) {
    if (load<uint8_t>(status) <= outcome) return;
    store<uint8_t>(status, outcome);
    store<uint8_t>(status + 1, scan_index());
}

}  // namespace

// vmu_count_present(name, blocks, status): how many card slots hold the file `name`. status[0] ends up as the best
// outcome over the slots, no better than it was on entry (0 file found, 2 absent with at least `blocks` free blocks,
// 3 absent without, 4 card error, 5 no card), status[1] as the slot of the last improvement. The original keeps the
// name in its 32-byte frame (below its six saved registers and pr) and re-reads the slot index from memory at every
// use, since the card service rewrites it.
int32_t count_present(uint32_t name, uint32_t blocks, uint32_t status) {
    GuestFrame frame(32);
    for (uint32_t i = 0; i < 6; ++i) store<uint32_t>(frame[28 - 4 * i], g_cpu.r[13 - i]);   // r13..r8
    store<uint32_t>(frame[4], g_cpu.pr);
    store<uint32_t>(frame[0], name);

    int32_t present = 0;
    store<uint8_t>(kScanIndex, 0);
    for (;;) {
        const uint32_t record = call_game<uint32_t>(kGetSlotRecord, static_cast<uint32_t>(scan_index()));
        bool examined = true;
        if (call_game<int32_t>(kSlotResponds, static_cast<uint32_t>(scan_index())) == 0) {
            note_outcome(status, kNoCard);
        } else if (load<int16_t>(record + kRecordReady) == 0) {
            examined = false;   // not filled in yet: the same slot again
        } else {
            const int32_t found =
                call_game<int32_t>(kFindFile, static_cast<uint32_t>(scan_index()), load<uint32_t>(frame[0]));
            if (found == kFileAbsent) {
                // The original reads the free-block count again for the second test.
                if (load<uint16_t>(record + kRecordFreeBlocks) < blocks)
                    note_outcome(status, kNoRoom);
                else if (load<uint16_t>(record + kRecordFreeBlocks) >= blocks)
                    note_outcome(status, kRoomForFile);
            } else if (found != 0) {
                note_outcome(status, kCardError);
            } else {
                ++present;
                store<uint8_t>(status, kFound);
                store<uint8_t>(status + 1, scan_index());
            }
        }
        if (examined) store<uint8_t>(kScanIndex, static_cast<uint8_t>(scan_index() + 1));
        if (scan_index() >= kSlotCount) break;
        idle_back_edge(kScanLoopHead);
    }
    return present;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11D830, vmu_count_present, game::save::count_present)
