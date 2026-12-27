// Small operations on the match camera's record: entering a state, clearing what follows from the previous one and
// resetting its motion.
#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "gfx/functions.h"
#include "guest.h"
#include "match/functions.h"
#include "player/action_word.h"
#include "player/functions.h"
#include "player/player.h"
#include "sound/functions.h"

namespace vs2::game::camera {
namespace {

// Global pointer cell: holds the address of the record cleared by reset_turn.
constexpr uint32_t kTurnStatePointer = 0x0C2E4970;

}  // namespace

// Sets the camera's state byte (+0xB0) and then flushes the dirty graphics state.
void set_state(camera::CameraRecord& cam, uint32_t state) {
    cam.state = static_cast<uint8_t>(state);
    call::gfx_flush_dirty_state.tail();
}

// Clears the camera's flag bytes (+0x5C..+0x66) and timers (+0x68..+0x9C), then the turn accumulators.
void clear_follow_flags(camera::CameraRecord& cam) {
    cam.limitsEasing = 0;
    cam.targetHeld = 0;
    cam.holding = 0;
    cam.blendMode = 0;
    cam.targetKnownFrames = 0;
    cam.offsetReach = 0.0f;
    cam.blendStep = 0.0f;
    cam.offset.y = 0.0f;
    cam.offset.z = 0.0f;
    cam.offset.x = 0.0f;
    call::camera_reset_turn.tail(cam);
}

// Puts the camera's motion fields back to rest: floats +0x04..+0x58 and others to 0.0, the pair at +0x78/+0x7C to
// 11.3, the previous shot (+0xCF) to 0xFF (none), the bytes at +0xA4/+0xA5 to 14. The stores appear in the order of the
// original, which is not address order.
void reset_motion(camera::CameraRecord& cam) {
    constexpr float kRestScale = 11.299999237060547f;
    constexpr uint8_t kNoSlot = 0xFF;
    cam.pitch = 0.0f;
    cam.pitchGoal = 0.0f;
    cam.eyeStep.z = 0.0f;
    cam.eyeStep.y = 0.0f;
    cam.eyeStep.x = 0.0f;
    cam.eyeTarget.z = 0.0f;
    cam.eyeTarget.y = 0.0f;
    cam.eyeTarget.x = 0.0f;
    cam.lookAtStep.z = 0.0f;
    cam.lookAtStep.y = 0.0f;
    cam.lookAtStep.x = 0.0f;
    cam.lookAtTarget.z = 0.0f;
    cam.lookAtTarget.y = 0.0f;
    cam.lookAtTarget.x = 0.0f;
    cam.lookAt.z = 0.0f;
    cam.lookAt.y = 0.0f;
    cam.lookAt.x = 0.0f;
    cam.previousEye.z = 0.0f;
    cam.previousEye.y = 0.0f;
    cam.previousEye.x = 0.0f;
    cam.eye.z = 0.0f;
    cam.eye.y = 0.0f;
    cam.eye.x = 0.0f;
    cam.targetHeld = 0;
    cam.limitsEasing = 0;
    cam.holding = 0;
    cam.holdTime = 0;
    cam.targetKnownFrames = 0;
    cam.aimHeading = 0;
    cam.blendStep = 0.0f;
    cam.blendStart.z = 0.0f;
    cam.blendStart.y = 0.0f;
    cam.blendStart.x = 0.0f;
    cam.blendMode = 0;
    cam.motionDirty = 0;
    cam.state = 0;
    cam.distanceGoal = kRestScale;
    cam.distance = kRestScale;
    cam.distanceStep = 0.0f;
    cam.shot = 0;
    cam.tracking = 0;
    cam.subjectClass = 0;
    cam.stateFrames = 0;
    cam.previousShot = kNoSlot;
    cam.offsetReach = 0.0f;
    cam.offset.z = 0.0f;
    cam.offset.y = 0.0f;
    cam.offset.x = 0.0f;
    cam.appliedTurnMode = 14;
    cam.turnMode = 14;
    cam.turnTick = 0;
    cam.lastTurnTick = 0;
    cam.turnTimer = 0;
    cam.lookAtZMax = 0.0f;
    cam.lookAtZMin = 0.0f;
    cam.eyeZMax = 0.0f;
    cam.eyeZMin = 0.0f;
    cam.heading = 0;
    cam.headingCopy = 0;
    cam.action = 0;
    cam.hold = 0;
    cam.swingTimer = 0.0f;
}

// Stores a byte at +0x5C and a half-word at +0x64 of the camera's record.
void start_hold(camera::CameraRecord& cam, uint32_t byteValue, uint32_t halfValue) {
    cam.holding = static_cast<uint8_t>(byteValue);
    cam.holdTime = static_cast<int16_t>(halfValue);
}

// Zeroes the camera's turn accumulators (+0xA8, +0xAC) and four fields of the record the global pointer designates.
// The pointer is read again before every store, as the original does.
void reset_turn(camera::CameraRecord& cam) {
    cam.lastTurnTick = 0;
    cam.turnTick = 0;
    store<uint32_t>(load<uint32_t>(kTurnStatePointer) + 8, 0);
    store<uint32_t>(load<uint32_t>(kTurnStatePointer) + 12, 0);
    store<float>(load<uint32_t>(kTurnStatePointer) + 16, 0.0f);
    store<float>(load<uint32_t>(kTurnStatePointer) + 20, 0.0f);
}

// Copies the camera's aim point (+0x18, +0x1C, +0x20) to three output addresses, one component at a time (the outputs
// may alias the record).
void aim_point(camera::CameraRecord& cam, float& outX, float& outY, float& outZ) {
    outX = cam.lookAt.x;
    outY = cam.lookAt.y;
    outZ = cam.lookAt.z;
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C076ED4, camera_set_state, game::camera::set_state)
VS2_GAME_FUNCTION(0x0C076FE4, camera_clear_follow_flags, game::camera::clear_follow_flags)
VS2_GAME_FUNCTION(0x0C076EDC, camera_reset_motion, game::camera::reset_motion)
VS2_GAME_FUNCTION(0x0C078BA8, camera_start_hold, game::camera::start_hold)
VS2_GAME_FUNCTION(0x0C0793BC, camera_reset_turn, game::camera::reset_turn)
VS2_GAME_FUNCTION(0x0C07A406, camera_get_aim_point, game::camera::aim_point)
