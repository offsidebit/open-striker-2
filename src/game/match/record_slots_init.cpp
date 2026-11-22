// Initialising a match record that carries a power gauge and two rows of three slot entries.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kResetPowerGauge = 0x0C08E41C;  // hud_reset_power_gauge(): reads only the context
constexpr uint32_t kSetUpSlotEntries = 0x0C09AC76; // the slot-entry set-up the original runs on into (record)

constexpr uint32_t kRecordKind = 0;                // word
constexpr uint32_t kRecordKindValue = 210;

}  // namespace

// match_record_init_with_slots @0C09A9F4: the record's fixed fields, in the original's store order, then the
// power gauge reset and the slot entries (a tail branch in the original).
void record_init_with_slots(uint32_t record) {
    {
        GuestFrame frame(8);   // r13 and pr
        store<uint32_t>(record + 12, 0);
        store<uint32_t>(record + 8, 0);
        store<uint32_t>(record + 4, 0);
        store<uint32_t>(record + 20, 1);
        store<uint32_t>(record + 16, 1);
        store<float>(record + 36, 0.0f);
        store<float>(record + 32, 0.0f);
        store<float>(record + 28, 0.0f);
        store<float>(record + 24, 0.0f);
        store<uint32_t>(record + kRecordKind, kRecordKindValue);
        store<uint32_t>(record + 44, 0);
        store<uint32_t>(record + 40, 0);
        store<uint32_t>(record + 52, 0);
        store<uint32_t>(record + 48, 0);
        store<uint32_t>(record + 64, 1);
        store<uint32_t>(record + 56, 1);
        store<uint32_t>(record + 68, 3);
        store<uint32_t>(record + 60, 3);
        call_game(kResetPowerGauge);
    }
    tail_call_game(kSetUpSlotEntries, record);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C09A9F4, match_record_init_with_slots, game::match::record_init_with_slots)
