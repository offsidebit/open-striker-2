// Motion speed model of the player.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {

// Per-frame update of a player's smoothed motion values from the world's two drive values (+14692 and +14696): a
// stamina-like level (0..100) is derived from the player's +72/+52 values, then a target speed is formed from the
// level and the drive value (the flag byte +192 picks one of two models), the two smoothed values (+700, +696) are
// moved toward the targets by fixed steps, and the product of the drive value and the smoothed value is stored (+692).
void player_calc_motion_speed(uint32_t player, ContextPointer context) {
    constexpr uint32_t kWorldDriveA = 14692, kWorldDriveB = 14696;
    constexpr uint32_t kLevelInput = 72, kLevelScale = 52, kModelFlag = 192;
    constexpr uint32_t kSmoothedA = 700, kSmoothedB = 696, kResult = 692;
    const float k52_5 = float_from_bits(0x42520000);
    const float k105 = float_from_bits(0x42D20000);
    const float k100 = float_from_bits(0x42C80000);
    const float k200 = float_from_bits(0x43480000);
    const float k289 = float_from_bits(0x43908000);
    const float kHalf = float_from_bits(0x3F000000);
    const float k0_3 = float_from_bits(0x3E999999);
    const float k21_25 = float_from_bits(0x41AA0000);
    const float k0_4 = float_from_bits(0x3ECCCCCC);
    const float k6 = float_from_bits(0x40C00000);
    const float k28_333 = float_from_bits(0x41E2AAAB);
    const float kStep = float_from_bits(0x3BA3D709);
    const MatchContext ctx(context);

    float x = load<float>(player + kLevelInput);
    float base = k52_5 * x + load<float>(ctx.world() + kWorldDriveA);
    float scaled = load<float>(player + kLevelScale) * base;
    float level = -scaled;
    level = level + k105;
    const float zero = 0.0f;
    if (zero > level) {
        level = zero;
    } else if (level > k100) {
        level = k100;
    }
    const float two = 1.0f + 1.0f;
    float target;    // fr4
    float smoothedGoal;  // fr8
    float limit;     // fr9 in the first model, fr6 in the second
    if (load<int8_t>(player + kModelFlag) == 0) {
        smoothedGoal = zero;
        const float drive = load<float>(ctx.world() + kWorldDriveB);
        float magnitude = (zero > drive) ? -drive : drive;
        float square = drive * drive;
        float a = magnitude / k21_25;
        square = square / k289;
        square = square / k0_4;
        square = square / two;
        a = a + square;
        float reduced = k100 - level;
        reduced = reduced / k200;
        reduced = reduced + kHalf;
        target = reduced;
        target = target * a;
        limit = k0_4;
        if (target > limit) target = limit;
    } else {
        smoothedGoal = k6;
        const float drive = load<float>(ctx.world() + kWorldDriveB);
        float magnitude = (zero > drive) ? -drive : drive;
        float square = drive * drive;
        level = level / k200;
        float a = magnitude / k28_333;
        square = square / k289;
        level = level + kHalf;
        square = square / k0_3;
        square = square / two;
        a = a + square;
        target = level;
        target = target * a;
        limit = k0_3;
        if (target > limit) target = limit;
    }
    float smoothed = load<float>(player + kSmoothedA);
    if (smoothedGoal > smoothed) {
        store<float>(player + kSmoothedA, load<float>(player + kSmoothedA) + k0_3);
    } else if (smoothed > smoothedGoal) {
        store<float>(player + kSmoothedA, load<float>(player + kSmoothedA) - k0_3);
    }
    smoothed = load<float>(player + kSmoothedB);
    if (target > smoothed) {
        store<float>(player + kSmoothedB, load<float>(player + kSmoothedB) + kStep);
    } else if (smoothed > target) {
        store<float>(player + kSmoothedB, load<float>(player + kSmoothedB) - kStep);
    }
    const float final = load<float>(player + kSmoothedB);
    store<float>(player + kResult, load<float>(ctx.world() + kWorldDriveB) * final);
}

// Sets the two ramp angles of a record (+64: +7281, +66: -7281) and then adds to one of them a correction computed from
// the record's offsets: the distance of the base record's float +752 from the record's +28, limited to 52.5 and scaled
// with the record's +32, in game angle units (182.04 per degree); the sign of +32 picks which side's flag byte
// (+58 or +59) of the base record decides whether +64 or (negated) +66 gets it.
void player_set_ramp_dist(uint32_t record) {
    constexpr uint32_t kBase = 0, kAngleHigh = 64, kAngleLow = 66, kPosition = 28, kHeading = 32;
    constexpr uint32_t kBaseValue = 752, kFlagPositive = 58, kFlagNegative = 59;
    constexpr uint16_t kRamp = 7281;
    const float kLimit = float_from_bits(0x42520000);   // 52.5
    const float kWidth = float_from_bits(0x42080000);   // 34.0
    const float kScale = float_from_bits(0x42200000);   // 40.0
    const float kUnits = float_from_bits(0x43360B60);   // 182.044434
    const uint32_t base = load<uint32_t>(record + kBase);
    store<uint16_t>(record + kAngleLow, static_cast<uint16_t>(-static_cast<int32_t>(kRamp)));
    store<uint16_t>(record + kAngleHigh, kRamp);
    const float baseValue = load<float>(base + kBaseValue);
    const float position = load<float>(record + kPosition);
    float distance = baseValue - position;
    const float zero = 0.0f;
    if (zero > distance) {
        const float negated = -baseValue;
        distance = negated + position;
    }
    if (distance > kLimit) distance = kLimit;
    const float heading = load<float>(record + kHeading);
    const float headingMagnitude = (zero > heading) ? -heading : heading;
    distance = distance / kLimit;
    float angle = headingMagnitude / kWidth;
    angle = angle * distance;
    float units = angle * kScale;
    units = units * kUnits;
    const bool positive = heading > zero;
    const int8_t flag = static_cast<int8_t>(load<uint8_t>(base + (positive ? kFlagPositive : kFlagNegative)));
    if (flag == 0) {
        const uint32_t delta = op_ftrc(-units);
        store<uint16_t>(record + kAngleLow, static_cast<uint16_t>(load<int16_t>(record + kAngleLow) + delta));
    } else {
        const uint32_t delta = op_ftrc(units);
        store<uint16_t>(record + kAngleHigh, static_cast<uint16_t>(load<int16_t>(record + kAngleHigh) + delta));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FFE22, player_calc_motion_speed, game::player::player_calc_motion_speed)
VS2_GAME_FUNCTION(0x0C0F0AC8, player_set_ramp_dist, game::player::player_set_ramp_dist)
