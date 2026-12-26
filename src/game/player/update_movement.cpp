// The movement tick that ends the view-following state steps. The record keeps a position (+0..+8) that steps
// toward a desired position (+48..+56), and a look-at point (+24..+32). The desired position is the look-at point
// moved by the distance +124 along the turned heading and raised by the camera pitch times that distance. The z of
// the look-at point stays between the near limits (+188, +192) and the position's z between the far limits (+180,
// +184). While +93 is set those limits ease in steps toward their outer values, but only in states 2 and 3 and only
// when the point has gone past an outer value; once both points are back inside the outer values +93 is cleared.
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

constexpr uint32_t kPositionZ = 8;  // float
constexpr uint32_t kLookAtZ = 32;  // floats
constexpr uint32_t kLimitFarNegative = 180, kLimitFarPositive = 184;  // floats: limits of the position's z
constexpr uint32_t kLimitNearNegative = 188, kLimitNearPositive = 192;  // floats: limits of the look-at z

constexpr uint8_t kStateWidenA = 2, kStateWidenB = 3, kStateEleven = 11, kStateFifteen = 15;
constexpr uint8_t kKindSix = 6;

constexpr float kFastStep = 0x1.999998p-3f;  // game value 0.199999988 (0x3E4CCCCC)
constexpr float kSlowStep = 0x1.999998p-5f;  // game value 0.049999997 (0x3D4CCCCC)

// One coordinate and its pair of limits, with the outer values the limits ease toward. An easing step is 0.2 when the
// coordinate lies beyond a point half a unit inside the outer value (which, having passed the outer value, it always
// does) and 0.05 otherwise.
struct LimitedAxis {
    uint32_t value, lowerLimit, upperLimit;
    float lowerOuter, upperOuter;
    float lowerFast, upperFast;
};

constexpr LimitedAxis kLookAtAxis{kLookAtZ, kLimitNearNegative, kLimitNearPositive, -26.0f, 30.0f, -25.5f, 29.5f};
constexpr LimitedAxis kPositionAxis{kPositionZ, kLimitFarNegative, kLimitFarPositive, -17.7f, 46.0f, -17.2f, 45.5f};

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

void update_limits(uint32_t record, uint8_t state, const LimitedAxis& axis) {
    const auto value = [&] { return load<float>(record + axis.value); };
    if (camera::camera_record(record).limitsEasing == 0) {
        store<float>(record + axis.upperLimit, axis.upperOuter);
        store<float>(record + axis.lowerLimit, axis.lowerOuter);
    } else if (state == kStateWidenB || state == kStateWidenA) {
        if (value() > axis.upperOuter) {
            const float step = value() > axis.upperFast ? kFastStep : kSlowStep;
            const float limit = load<float>(record + axis.upperLimit);
            store<float>(record + axis.upperLimit, call::math_clamp_offset_float(limit, axis.upperOuter, step));
        } else if (!(value() > axis.lowerOuter)) {
            const float step = !(value() > axis.lowerFast) ? kFastStep : kSlowStep;
            const float limit = load<float>(record + axis.lowerLimit);
            store<float>(record + axis.lowerLimit, call::math_clamp_offset_float(limit, axis.lowerOuter, step));
        }
    }
    const float upper = load<float>(record + axis.upperLimit);
    const float lower = load<float>(record + axis.lowerLimit);
    store<float>(record + axis.value, limit_between(value(), upper, lower));
}

bool inside_outer(uint32_t record, const LimitedAxis& axis) {
    const float value = load<float>(record + axis.value);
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

    if (cam.holding == 0) update_limits(record, state, kLookAtAxis);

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

    if (cam.holding == 0) update_limits(record, state, kPositionAxis);

    if (inside_outer(record, kLookAtAxis) && inside_outer(record, kPositionAxis)) {
        cam.limitsEasing = 0;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079F2C, player_update_movement, game::player::update_movement)
