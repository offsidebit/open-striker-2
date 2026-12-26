// The reset of a player's motion and turn state the match scene runs when it lines the players up: both resets, then
// the speed, turn and reach values of a standing player.
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/functions.h"

namespace vs2::game::player {

// player_reset_motion_turn_small @0C078378: player_reset_motion and player_reset_turn_state on `player`, then the
// floats +108/+36 and +116/+44 to 0, +112/+40 to 1.8, +120/+124 to 10, +84/+88 to 5 and the byte +176 to 14.
void reset_motion_turn_small(uint32_t player) {
    camera::CameraRecord& cam = camera::camera_record(player);
    constexpr float kTurnRate = 0x1.ccccccp+0f;   // 1.8 (0x3FE66666)
    constexpr float kReach = 10.0f, kStep = 5.0f;
    call::player_reset_motion(player);
    call::player_reset_turn_state(player);
    cam.blendStart.x = 0.0f;
    cam.lookAtTarget.x = 0.0f;
    cam.blendStart.y = kTurnRate;
    cam.lookAtTarget.y = kTurnRate;
    cam.blendStart.z = 0.0f;
    cam.lookAtTarget.z = 0.0f;
    cam.distanceGoal = kReach;
    cam.distance = kReach;
    cam.pitch = kStep;
    cam.pitchGoal = kStep;
    cam.state = 14;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078378, player_reset_motion_turn_small, game::player::reset_motion_turn_small)
