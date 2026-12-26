// The second tracked point of a player record: its position moves toward a requested position by at most a length
// the caller chooses (player_dispatch_state passes it per state). The same scheme as clamp_velocity
// (velocity_clamp.cpp) on the record's +24 block, with the clamp's parameter table at 0C12C1E0.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClamped = 60;                // x, y, z floats: the clamped displacement
constexpr uint32_t kClampTable = 0x0C12C1E0;     // parameter table handed to the clamp

}  // namespace

// When the "known" byte is below 2 the displacement is cleared and the position set to the target. The
// displacement (target - position) is clamped to `limit` by vec_clamp_length3 and added to the position.
void step_toward_target_limited(uint32_t player, float limit) {
    camera::CameraRecord& cam = camera::camera_record(player);
    if (cam.targetKnownFrames < 2) {
        const float zero = 0.0f;
        cam.lookAtStep.z = zero;
        cam.lookAtStep.y = zero;
        cam.lookAtStep.x = zero;
        cam.lookAt.x = cam.lookAtTarget.x;
        cam.lookAt.y = cam.lookAtTarget.y;
        cam.lookAt.z = cam.lookAtTarget.z;
    }
    const float dx = cam.lookAtTarget.x - cam.lookAt.x;
    const float dy = cam.lookAtTarget.y - cam.lookAt.y;
    const float dz = cam.lookAtTarget.z - cam.lookAt.z;
    call::vec_clamp_length3(player, kClampTable, player + kClamped, player + kClamped + 4, limit, dx, dy, dz,
                            player + kClamped + 8);
    cam.lookAt.x = cam.lookAt.x + cam.lookAtStep.x;
    cam.lookAt.y = cam.lookAt.y + cam.lookAtStep.y;
    cam.lookAt.z = cam.lookAt.z + cam.lookAtStep.z;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079E64, player_step_toward_target_limited, game::player::step_toward_target_limited)
