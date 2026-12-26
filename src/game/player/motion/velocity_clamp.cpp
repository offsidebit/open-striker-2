// Per-step velocity update: clamps the displacement towards the target to a state-dependent length and applies it.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClamped = 72;                   // x, y, z floats: the clamped displacement (+0x48, +0x4C, +0x50)
constexpr uint32_t kClampTable = 0x0C12C1D0;        // parameter table handed to the clamp
constexpr float kTinyLimit = 0x1.0c6f7ap-20f;  // game value 9.99999997e-07 (states 10, 16, 5, 9)
constexpr float kNormalLimit = 0x1.47ae14p-2f;  // game value 0.319999993

}  // namespace

// Applies the displacement towards the target: when the "known" byte is below 2 the previous position is first set
// to the target (and the displacement cleared); the displacement (target - previous) is clamped to a limit that is
// tiny for states 5, 9, 10 and 16 and about 0.32 otherwise, and the clamped vector is added to the previous
// position.
void clamp_velocity(uint32_t player) {
    camera::CameraRecord& cam = camera::camera_record(player);
    const int32_t state = static_cast<int8_t>(cam.state);
    if (cam.targetKnownFrames < 2) {
        const float zero = 0.0f;
        cam.eyeStep.z = zero;
        cam.eyeStep.y = zero;
        cam.eyeStep.x = zero;
        cam.eye.x = cam.eyeTarget.x;
        cam.eye.y = cam.eyeTarget.y;
        cam.eye.z = cam.eyeTarget.z;
    }
    const float dx = cam.eyeTarget.x - cam.eye.x;
    const float dy = cam.eyeTarget.y - cam.eye.y;
    const float dz = cam.eyeTarget.z - cam.eye.z;
    const uint32_t code = static_cast<uint8_t>(state);
    const bool tiny = code == 10 || code == 16 || code == 5 || code == 9;
    const float limit = tiny ? kTinyLimit : kNormalLimit;
    call::vec_clamp_length3(player, kClampTable, player + kClamped, player + kClamped + 4, limit, dx, dy, dz,
                            player + kClamped + 8);
    cam.eye.x = cam.eye.x + cam.eyeStep.x;
    cam.eye.y = cam.eye.y + cam.eyeStep.y;
    cam.eye.z = cam.eye.z + cam.eyeStep.z;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A2A8, player_step_toward_target_clamped, game::player::clamp_velocity)
