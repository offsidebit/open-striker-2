// The movement tick that ends the view-following state steps. The camera's eye steps toward its target and it looks at
// lookAt. The eye's target is the look-at point moved by `distance` along the turned heading and raised by the pitch
// times that distance. The z of lookAt stays between lookAtZMin and lookAtZMax and the eye's z between eyeZMin and
// eyeZMax. While limitsEasing is set those limits ease in steps toward their outer values, but only in states 2 and 3
// and only when the point has gone past an outer value; once both points are back inside the outer values it is cleared.
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "camera/functions.h"
#include "guest.h"
#include "math/fsca.h"
#include "math/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint8_t kStateWidenA = 2, kStateWidenB = 3, kStateEleven = 11, kStateFifteen = 15;
constexpr uint8_t kKindSix = 6;

constexpr float kFastStep = 0x1.999998p-3f;  // game value 0.199999988 (0x3E4CCCCC)
constexpr float kSlowStep = 0x1.999998p-5f;  // game value 0.049999997 (0x3D4CCCCC)

// The outer values the limits of one coordinate ease toward. An easing step is 0.2 when the coordinate lies beyond a
// point half a unit inside the outer value (which, having passed the outer value, it always does) and 0.05 otherwise.
struct LimitedAxis {
    float lowerOuter, upperOuter;
    float lowerFast, upperFast;
};

constexpr LimitedAxis kLookAtAxis{-26.0f, 30.0f, -25.5f, 29.5f};
constexpr LimitedAxis kEyeAxis{-17.7f, 46.0f, -17.2f, 45.5f};

// `value` held between the limits. With the limits in order this is a clamp; with them crossed the upper limit wins
// whenever the value lies below it and the lower one whenever the value lies above it.
float limit_between(float value, float upper, float lower) {
    if (upper > lower) {
        if (lower > value) return lower;
        if (value > upper) return upper;
        return value;
    }
    if (upper > value) return upper;
    if (value > lower) return lower;
    return value;
}

// `state` is the camera's state as the tick found it: the state routines can change it before the second call.
void update_limits(const camera::CameraRecord& cam, uint8_t state, float& value, float& lowerLimit, float& upperLimit,
                   const LimitedAxis& axis) {
    if (cam.limitsEasing == 0) {
        upperLimit = axis.upperOuter;
        lowerLimit = axis.lowerOuter;
    } else if (state == kStateWidenB || state == kStateWidenA) {
        if (value > axis.upperOuter) {
            const float step = value > axis.upperFast ? kFastStep : kSlowStep;
            upperLimit = call::math_clamp_offset_float(upperLimit, axis.upperOuter, step);
        } else if (!(value > axis.lowerOuter)) {
            const float step = !(value > axis.lowerFast) ? kFastStep : kSlowStep;
            lowerLimit = call::math_clamp_offset_float(lowerLimit, axis.lowerOuter, step);
        }
    }
    value = limit_between(value, upperLimit, lowerLimit);
}

bool inside_outer(float value, const LimitedAxis& axis) {
    return !(value > axis.upperOuter) && value > axis.lowerOuter;
}

}  // namespace

// player_update_movement: see the file comment. A running hold (+92 == 1) or +93 picks the target heading, otherwise
// the turn rate is applied; a running hold also leaves the limits alone. States 11 and 15 run their own routines
// instead of the step toward the desired position; kind 6 adds its own step, and a desired height
// below zero is raised to zero.
void update_movement(uint32_t record) {
    camera::CameraRecord& cam = camera::camera_record(record);
    const uint8_t state = cam.state;
    const float pitch = call::camera_update_pitch(record);
    const bool targeted = cam.limitsEasing == 1 || cam.holding == 1;
    const uint32_t heading = targeted ? call::motion_target_heading(record) : call::player_apply_turn_rate(record);

    if (cam.holding == 0) update_limits(cam, state, cam.lookAt.z, cam.lookAtZMin, cam.lookAtZMax, kLookAtAxis);

    const math::SineCosine direction = math::fsca_sin_cos(heading);
    cam.eyeTarget.x = direction.sin * cam.distance + cam.lookAt.x;
    cam.eyeTarget.z = cam.distance * direction.cos + cam.lookAt.z;
    cam.eyeTarget.y = pitch * cam.distance;

    if (state == kStateEleven) {
        call::camera_replay_shot_step(record);
    } else if (state == kStateFifteen) {
        call::camera_replay_adjust_toward_player(record);
    } else {
        call::player_step_toward_target_clamped(record);
    }
    if (cam.stance == kKindSix) call::player_clamp_pos_58_24(record);
    if (0.0f > cam.eyeTarget.y) cam.eyeTarget.y = 0.0f;

    if (cam.holding == 0) update_limits(cam, state, cam.eye.z, cam.eyeZMin, cam.eyeZMax, kEyeAxis);

    if (inside_outer(cam.lookAt.z, kLookAtAxis) && inside_outer(cam.eye.z, kEyeAxis)) {
        cam.limitsEasing = 0;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079F2C, player_update_movement, game::player::update_movement)
