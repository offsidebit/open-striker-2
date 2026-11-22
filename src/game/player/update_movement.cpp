// The movement tick that ends the view-following state steps. The record keeps a position (+0..+8) that steps
// toward a desired position (+48..+56), and a look-at point (+24..+32). The desired position is the look-at point
// moved by the distance +124 along the turned heading and raised by the camera pitch times that distance. The z of
// the look-at point stays between the near limits (+188, +192) and the position's z between the far limits (+180,
// +184). While +93 is set those limits ease in steps toward their outer values, but only in states 2 and 3 and only
// when the point has gone past an outer value; once both points are back inside the outer values +93 is cleared.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kUpdatePitch = 0x0C078BD4;        // camera_update_pitch(record) -> pitch
constexpr uint32_t kTargetHeading = 0x0C078EB4;      // motion_target_heading(record) -> heading
constexpr uint32_t kApplyTurnRate = 0x0C078E6C;      // player_apply_turn_rate(record) -> heading
constexpr uint32_t kClampOffset = 0x0C07A452;        // math_clamp_offset_float(target, value, limit) -> float
constexpr uint32_t kStepState11 = 0x0C0D3480;        // camera_replay_shot_step(record): run in state 11 instead of the step
constexpr uint32_t kStepState15 = 0x0C0D76B8;        // sub_0c0d76b8(record): run in state 15 instead of the step
constexpr uint32_t kStepTowardTarget = 0x0C07A2A8;   // player_step_toward_target_clamped(record)
constexpr uint32_t kKind6Step = 0x0C078904;          // sub_0c078904(record): extra step for kind 6

constexpr uint32_t kPositionZ = 8;                   // float
constexpr uint32_t kLookAtX = 24, kLookAtZ = 32;     // floats
constexpr uint32_t kDesiredX = 48, kDesiredY = 52, kDesiredZ = 56;  // floats
constexpr uint32_t kHoldActive = 92;                 // byte: 1 while a hold runs
constexpr uint32_t kLimitsEasing = 93;               // byte: non-zero while the limits ease toward the outer values
constexpr uint32_t kDistance = 124;                  // float
constexpr uint32_t kState = 176;                     // byte
constexpr uint32_t kLimitFarNegative = 180, kLimitFarPositive = 184;    // floats: limits of the position's z
constexpr uint32_t kLimitNearNegative = 188, kLimitNearPositive = 192;  // floats: limits of the look-at z
constexpr uint32_t kKind = 205;                      // byte

constexpr uint8_t kStateWidenA = 2, kStateWidenB = 3, kStateEleven = 11, kStateFifteen = 15;
constexpr uint8_t kKindSix = 6;

constexpr float kFastStep = 0x1.999998p-3f;          // game value 0.199999988 (0x3E4CCCCC)
constexpr float kSlowStep = 0x1.999998p-5f;          // game value 0.049999997 (0x3D4CCCCC)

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
    if (load<int8_t>(record + kLimitsEasing) == 0) {
        store<float>(record + axis.upperLimit, axis.upperOuter);
        store<float>(record + axis.lowerLimit, axis.lowerOuter);
    } else if (state == kStateWidenB || state == kStateWidenA) {
        if (value() > axis.upperOuter) {
            const float step = value() > axis.upperFast ? kFastStep : kSlowStep;
            const float limit = load<float>(record + axis.upperLimit);
            store<float>(record + axis.upperLimit, call_game<float>(kClampOffset, limit, axis.upperOuter, step));
        } else if (!(value() > axis.lowerOuter)) {
            const float step = !(value() > axis.lowerFast) ? kFastStep : kSlowStep;
            const float limit = load<float>(record + axis.lowerLimit);
            store<float>(record + axis.lowerLimit, call_game<float>(kClampOffset, limit, axis.lowerOuter, step));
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
    GuestFrame frame(3 * 4 + 3 * 4 + 4 + 12);  // r11..r13, fr13..fr15, the return address and 12 bytes of locals
    const uint8_t state = load<uint8_t>(record + kState);
    const float pitch = call_game<float>(kUpdatePitch, record);
    const bool targeted = load<uint8_t>(record + kLimitsEasing) == 1 || load<uint8_t>(record + kHoldActive) == 1;
    const uint32_t heading = call_game<uint32_t>(targeted ? kTargetHeading : kApplyTurnRate, record);

    if (load<int8_t>(record + kHoldActive) == 0) update_limits(record, state, kLookAtAxis);

    const math::SineCosine direction = math::fsca_sin_cos(heading);
    store<float>(record + kDesiredX, direction.sin * load<float>(record + kDistance) + load<float>(record + kLookAtX));
    store<float>(record + kDesiredZ, load<float>(record + kDistance) * direction.cos + load<float>(record + kLookAtZ));
    store<float>(record + kDesiredY, pitch * load<float>(record + kDistance));

    if (state == kStateEleven) {
        call_game<void>(kStepState11, record);
    } else if (state == kStateFifteen) {
        call_game<void>(kStepState15, record);
    } else {
        call_game<void>(kStepTowardTarget, record);
    }
    if (load<uint8_t>(record + kKind) == kKindSix) call_game<void>(kKind6Step, record);
    if (0.0f > load<float>(record + kDesiredY)) store<float>(record + kDesiredY, 0.0f);

    if (load<int8_t>(record + kHoldActive) == 0) update_limits(record, state, kPositionAxis);

    if (inside_outer(record, kLookAtAxis) && inside_outer(record, kPositionAxis)) {
        store<uint8_t>(record + kLimitsEasing, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079F2C, player_update_movement, game::player::update_movement)
