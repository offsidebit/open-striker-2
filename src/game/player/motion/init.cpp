// Motion initialisation for a state: clears the motion and turn state, then loads the state's default parameters.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/functions.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Defaults written at the end: the aim's target and the blend start at (0, kUp, 0), a pair of distances and a pair of
// pitches.
constexpr float kUp = 0x1.333332p+0f;               // game value 1.19999993
constexpr float kPairAValue = 13.0f;
constexpr float kPairBValue = 6.0f;
constexpr uint32_t kCounterStart = 100;

}  // namespace

// Resets the motion fields (only when flagged) and the turn state, then stores the default parameters.
void init_motion_state(uint32_t player) {
    camera::CameraRecord& cam = camera::camera_record(player);
    if (cam.motionDirty != 0) call::player_reset_motion(player);
    call::player_reset_turn_state(player);
    constexpr float kZero = 0.0f;
    cam.blendStart.x = kZero;
    cam.lookAtTarget.x = kZero;
    cam.blendStart.y = kUp;
    cam.lookAtTarget.y = kUp;
    cam.blendStart.z = kZero;
    cam.lookAtTarget.z = kZero;
    cam.distanceGoal = kPairAValue;
    cam.distance = kPairAValue;
    cam.pitch = kPairBValue;
    cam.pitchGoal = kPairBValue;
    cam.state = 1;
    cam.tracking = kCounterStart;
}

// Initialisation for the first state variant: clears motion and turn state, then loads one of two parameter sets
// depending on the halfword at +8 of the context's +0x34 record (1 selects the second set).
void init_state_a(uint32_t player, ContextPointer context) {
    camera::CameraRecord& cam = camera::camera_record(player);
    constexpr uint32_t kContextModeRecord = 52;       // in the context: record whose halfword at +8 selects the set
    constexpr uint32_t kModeOffset = 8;
    {
        call::player_reset_motion(player);
        call::player_reset_turn_state(player);
    }
    if (load<int16_t>(load<uint32_t>(context.address + kContextModeRecord) + kModeOffset) == 1) {
        constexpr float kStartX = 5.0f, kStartY = 1.0f, kStartZ = 42.0f;
        cam.eye.x = kStartX;
        cam.eye.y = kStartY;
        cam.eye.z = kStartZ;
        cam.blendStart.x = kStartX;
        cam.lookAt.x = kStartX;
        cam.lookAtTarget.x = kStartX;
    } else {
        constexpr float kStartX = 18.0f, kStartY = 2.0f, kStartZ = 36.0f;
        cam.eye.x = kStartX;
        cam.eye.y = kStartY;
        cam.eye.z = kStartZ;
        cam.blendStart.x = 0.0f;
        cam.lookAt.x = 0.0f;
        cam.lookAtTarget.x = 0.0f;
    }
    constexpr float kHalf = 0.5f, kBig = 34.0f;
    cam.blendStart.y = kHalf;
    cam.lookAt.y = kHalf;
    cam.lookAtTarget.y = kHalf;
    cam.blendStart.z = kBig;
    cam.lookAt.z = kBig;
    cam.lookAtTarget.z = kBig;
    cam.state = 17;
}

// Initialisation for the second state variant: clears motion and turn state, zeroes three flag bytes, then derives
// the parameters from the record the context's current slot selects (two float scalings and a signed 16-bit angle
// whose sign comes from a byte of that record) and sets fixed values for the rest.
void init_state_b(uint32_t player, ContextPointer context) {
    camera::CameraRecord& cam = camera::camera_record(player);
    constexpr uint32_t kContextCurrent = 24;          // in the context: record whose byte at +8 selects the slot
    constexpr uint32_t kCurrentSlotByte = 8;
    constexpr uint32_t kContextSlotRecords = 76;      // in the context: words indexed by slot
    constexpr uint32_t kRecordWidth = 76, kRecordHeight = 68;        // floats of the slot record that are scaled
    constexpr uint32_t kRecordSide = 48;              // byte of the slot record: selects the sign of the angle
    constexpr float kWidthScale = 0x1.4CCCCCp-1f;     // game value 0.649999976
    constexpr float kHeightScale = 0x1.B33332p-1f;    // game value 0.849999964
    constexpr float kRate = 0x1.999998p+0f;          // game value 1.5999999
    constexpr int32_t kAngle = 8192;
    // The record is read in the delay slot of the first call, before the reset runs.
    const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
    const uint32_t slot = load<uint8_t>(current + kCurrentSlotByte);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotRecords + 4 * slot);
    call::player_reset_motion(player);
    call::player_reset_turn_state(player);
    cam.motionDirty = 0;
    cam.state = 0;
    cam.targetKnownFrames = 0;
    const float scaledWidth = load<float>(record + kRecordWidth) * kWidthScale;
    cam.blendStart.x = scaledWidth;
    cam.lookAt.x = scaledWidth;
    cam.lookAtTarget.x = scaledWidth;
    const float scaledHeight = load<float>(record + kRecordHeight) * kHeightScale;
    cam.blendStart.z = scaledHeight;
    cam.lookAt.z = scaledHeight;
    cam.lookAtTarget.z = scaledHeight;

    const auto signedAngle = [&]() { return load<int8_t>(record + kRecordSide) == 0 ? kAngle : -kAngle; };
    uint32_t angle;
    if (signedAngle() < 0) {
        angle = 0u - (static_cast<uint32_t>(0 - signedAngle()) & 0xFFFF);
    } else {
        angle = static_cast<uint32_t>(signedAngle()) & 0xFFFF;
    }
    cam.heading = angle;
    cam.lookAt.y = kRate;
    cam.blendStart.y = kRate;
    cam.lookAtTarget.y = kRate;
    cam.distanceGoal = 9.0f;
    cam.distance = 9.0f;
    cam.pitch = -5.5f;
    cam.pitchGoal = -5.5f;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07725A, player_init_state_two_param_sets, game::player::init_state_a)
VS2_GAME_FUNCTION(0x0C077CA4, player_init_state_from_slot_record, game::player::init_state_b)
VS2_GAME_FUNCTION(0x0C077F18, player_init_motion_state, game::player::init_motion_state)
