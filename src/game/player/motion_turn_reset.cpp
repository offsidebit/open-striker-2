// The reset of a player's motion and turn state the match scene runs when it lines the players up: both resets, then
// the speed, turn and reach values of a standing player.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {

// player_reset_motion_turn_small @0C078378: player_reset_motion and player_reset_turn_state on `player`, then the
// floats +108/+36 and +116/+44 to 0, +112/+40 to 1.8, +120/+124 to 10, +84/+88 to 5 and the byte +176 to 14.
void reset_motion_turn_small(uint32_t player) {
    constexpr uint32_t kResetMotion = 0x0C076EDC, kResetTurnState = 0x0C0793BC;
    constexpr float kTurnRate = 0x1.ccccccp+0f;   // 1.8 (0x3FE66666)
    constexpr float kReach = 10.0f, kStep = 5.0f;
    {
        GuestFrame frame(8);   // saved r13 and pr
        call_game(kResetMotion, player);
        call_game(kResetTurnState, player);
    }
    store<float>(player + 108, 0.0f);
    store<float>(player + 36, 0.0f);
    store<float>(player + 112, kTurnRate);
    store<float>(player + 40, kTurnRate);
    store<float>(player + 116, 0.0f);
    store<float>(player + 44, 0.0f);
    store<float>(player + 120, kReach);
    store<float>(player + 124, kReach);
    store<float>(player + 84, kStep);
    store<float>(player + 88, kStep);
    store<uint8_t>(player + 176, 14);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078378, player_reset_motion_turn_small, game::player::reset_motion_turn_small)
