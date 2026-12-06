// A player's request for a lane entry: the lane entries are reset, the action is requested and the entry the
// controller's player number picks (the second for numbers 0..10, the first for the others) is marked with state 3.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {

// player_lane_entry_request @0C0B660A: sets the byte +204 of the controller's player to 4, resets the lane entries,
// requests action 33 of the table at 0C138CB0 for `actor` (its third argument), sets pending action 60 (0, 0, 0)
// and sets byte +1 of lane entry 1 (player number / 11 == 0) or 0 to 3.
void lane_entry_request(uint32_t /*unused*/, uint32_t /*unused*/, uint32_t actor, ContextPointer context) {
    constexpr uint32_t kInitLaneEntries = 0x0C08EADC, kRequestActionWithBit = 0x0C0B5A7E;
    constexpr uint32_t kSetPendingAction = 0x0C0B96DC;
    constexpr uint32_t kActionTable = 0x0C138CB0, kEntryPointers = 0x0C2E65A4;
    constexpr uint8_t kRequested = 3;
    {
        GuestFrame frame(12);   // saved fr15 and pr, the actor
        store<uint8_t>(load<uint32_t>(context.address + 28) + 204, 4);
        call_game(kInitLaneEntries);
        call_game(kRequestActionWithBit, actor, kActionTable, 33u, 0u);
        call_game(kSetPendingAction, 0u, 60u, 0.0f, 0.0f);
    }
    const int32_t number = static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + 8) + 176));
    const uint32_t entry = game_div(number, 11) == 0 ? load<uint32_t>(kEntryPointers + 4) : load<uint32_t>(kEntryPointers);
    store<uint8_t>(entry + 1, kRequested);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B660A, player_lane_entry_request, game::player::lane_entry_request)
