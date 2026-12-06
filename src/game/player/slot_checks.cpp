// Two small player checks: the jump stub in front of player_check_slot, and the clearing of a player's action byte
// +100 once the team's row masks overlap the AI table row.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {

// The stub at 0C0DB1C0: a plain branch to player_check_slot(player), whose result it returns.
int32_t check_slot_thunk(uint32_t player) {
    constexpr uint32_t kCheckSlot = 0x0C0DBBBA;
    return tail_call_game<int32_t>(kCheckSlot, player);
}

// With the player's action byte +100 equal to 1: asks ai_table_row_overlaps_masks about the row mask word of the
// player's team (context +92, indexed by the player's s8 +12) and clears the byte when it answers 1. Returns what the
// original leaves in r0: the action byte when it is not 1, else the answer when it is not 1, else 100.
int32_t check_action_row_masks(uint32_t player, ContextPointer context) {
    constexpr uint32_t kRowOverlaps = 0x0C09C7B8;   // ai_table_row_overlaps_masks(mask word) -> 1 on overlap
    constexpr uint32_t kActionByte = 100, kPlayerTeam = 12, kCtxRowMasks = 92;
    const int32_t action = load<int8_t>(player + kActionByte);
    if (action != 1) return action;
    const GuestFrame frame(8);   // r13 and pr
    const int32_t team = load<int8_t>(player + kPlayerTeam);
    const uint32_t masks = load<uint32_t>(context.address + kCtxRowMasks + 4 * static_cast<uint32_t>(team));
    const int32_t overlap = call_game<int32_t>(kRowOverlaps, masks);
    if (overlap != 1) return overlap;
    store<uint8_t>(player + kActionByte, 0);
    return static_cast<int32_t>(kActionByte);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DB1C0, player_check_slot_thunk, game::player::check_slot_thunk)
VS2_GAME_FUNCTION(0x0C0E77AC, player_check_action_row_masks, game::player::check_action_row_masks)
