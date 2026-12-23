// The frame update of the four ball-follower slot records (pointers at 0C2E65A4, stepped by ai_slot_record_step).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotRecords = 0x0C2E65A4;   // four pointers to slot records
constexpr uint32_t kSlotRecordCount = 4;

}  // namespace

// ai_update_all_slots @0C08EF70: steps each slot record in order.
void update_all_slot_records() {
    GuestFrame frame(12);   // r13, r12, pr
    const uint32_t end = kSlotRecords + 4 * kSlotRecordCount;
    uint32_t entry = kSlotRecords;
    do {
        const uint32_t record = load<uint32_t>(entry);
        entry += 4;
        call::ai_slot_record_step(record);
    } while (entry < end);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08EF70, ai_update_all_slots, game::player::update_all_slot_records)
