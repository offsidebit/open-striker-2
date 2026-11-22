// Switching an AI record to another action slot.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRefreshSlotTable = 0x0C0E7654;  // player_refresh_slot_table(slot table, row)

// AI record.
constexpr uint32_t kSlot = 8;           // u8: the action slot
constexpr uint32_t kSlotPhase = 9;      // u8
constexpr uint32_t kSlotStep = 10;      // u8
constexpr uint32_t kSlotLatch = 11;     // u8: set to 8 by a slot change while non-zero
constexpr uint32_t kSlotTable = 4;      // word: the slot table record
constexpr uint32_t kSlotTimer = 104;    // word
constexpr uint32_t kSlotTarget = 140;   // word: the world's tracked object at the slot change
constexpr uint32_t kSlotFlag = 157;     // u8
constexpr uint8_t kLatchRestart = 8;

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kWorldTrackedObject = 14496;

}  // namespace

// player_set_action_slot @0C09CB96
void set_action_slot(uint32_t record, uint32_t slot, ContextPointer context) {
    GuestFrame frame(8);   // r13, pr
    store<uint8_t>(record + kSlot, static_cast<uint8_t>(slot));
    store<uint8_t>(record + kSlotPhase, 0);
    store<uint8_t>(record + kSlotStep, 0);
    store<uint32_t>(record + kSlotTimer, 0);
    store<uint8_t>(record + kSlotFlag, 0);
    call_game(kRefreshSlotTable, load<uint32_t>(record + kSlotTable), 0);
    if (load<int8_t>(record + kSlotLatch) != 0) store<uint8_t>(record + kSlotLatch, kLatchRestart);
    store<uint32_t>(record + kSlotTarget,
                    load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldTrackedObject));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09CB96, player_set_action_slot, game::player::set_action_slot)
