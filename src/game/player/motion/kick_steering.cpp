// Steering of a kick record while the kick is being aimed: pulls the record's heading word and its three float
// accumulators towards the angle the kick should be struck at, using one row of a rate table per kick kind.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextAimRecord = 24;     // context: pointer to a record whose s16 +60 is the base heading
constexpr uint32_t kAimRecordBaseHeading = 60;

// Kick record fields.
constexpr uint32_t kRecordHeading = 40;        // word: 16-bit heading, 65536 = a full turn
constexpr uint32_t kRecordTurnOffset = 44;     // word: signed 16-bit angle, built up by the last step
constexpr uint32_t kRecordAccumulatorA = 52;   // float, capped at kAccumulatorCap
constexpr uint32_t kRecordAccumulatorB = 56;   // float
constexpr uint32_t kRecordSpin = 60;           // float
constexpr uint32_t kRecordPower = 68;          // float
constexpr uint32_t kRecordKind = 88;           // u8

// Player fields.
constexpr uint32_t kPlayerFlags = 24;          // word; bit 1 mirrors the kick
constexpr uint32_t kPlayerX = 1136;            // float

// Rate table: one row of six floats per kick family. The first three are used while the heading is still to be
// closed (error on the near side), the last three on the far side: {spin gain, accumulator gain, turn gain}.
constexpr uint32_t kRateTable = 0x0C16E7B0;
constexpr uint32_t kRowGeneral = 48;           // kinds 4, 5 and 6
constexpr uint32_t kRowSpecial = 72;           // kind 10
constexpr uint32_t kRowNear = 0, kRowFar = 12;
constexpr uint32_t kGainSpin = 0, kGainAccumulator = 4, kGainTurn = 8;

constexpr uint8_t kKindFourth = 4, kKindFifth = 5, kKindSixth = 6, kKindSpecial = 10;

constexpr float kPowerLimit = 30.0f;           // power divisor and the cap of the first accumulator
constexpr float kGeneralPowerOffset = -70.0f;  // kinds other than 10 start at power - 70
constexpr float kSpecialPowerDivisor = 100.0f;
constexpr float kEdgeX = 22.5f;                // beyond this |x| the kick is boosted
constexpr float kEdgeBoostHalf = 0.5f;
constexpr float kTurnToHeading = 0x1.6c16cp+7f;    // 182.04443: 65536 / 360 (0x43360B60)
constexpr float kGeneralStep = 0x1.b33332p+2f;     // 6.8 (0x40D99999)
constexpr float kSpecialStep = 5.0f;
constexpr float kErrorScale = 2730.0f;             // heading error that counts as 1.0
constexpr float kSpinScale = 0x1.c9ba5ep-1f;       // 0.894 (0x3F64DD2F)
constexpr float kPowerRamp = 0x1.a1cacp-2f;        // 0.408 (0x3ED0E560)
constexpr float kHeadingKick = 546.0f;             // heading change per unit of sign, kinds other than 10
constexpr float kHeadingKickSpecial = 1638.0f;     // the same for kind 10

constexpr int32_t kTurnStepGeneral = 5, kTurnStepSpecial = -10;
constexpr int32_t kErrorLimitGeneral = 2730, kErrorLimitSpecial = 910;
constexpr int32_t kMirrorShift = 4551;
constexpr int32_t kNearErrorLimit = 2730;      // the error is clamped to this when closing in

int16_t clamp_error(int32_t error, int32_t limit) {
    if (error < -limit) return static_cast<int16_t>(-limit);
    if (limit < error) return static_cast<int16_t>(limit);
    return static_cast<int16_t>(error);
}

}  // namespace

// kick_steering @0C0F8DD8: steers `record` (the match's kick record) for the kicking `player`. Only kinds 4, 5, 6 and
// 10 are steered. A target heading is derived from the context's base heading and a fixed turn (mirrored by bit 1
// of the player's flags); the signed error to it decides which half of the rate row applies, how much the spin and
// the two accumulators grow and how the heading and the turn offset move.
void kick_steering(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t baseHeading =
        load<uint16_t>(load<uint32_t>(context.address + kContextAimRecord) + kAimRecordBaseHeading);
    const uint8_t kind = load<uint8_t>(record + kRecordKind);
    if (kind != kKindFourth && kind != kKindFifth && kind != kKindSixth && kind != kKindSpecial) return;
    const bool special = kind == kKindSpecial;

    // How far along the kick is, 0..1 or more.
    float power;
    if (special) {
        power = load<float>(record + kRecordPower) / kSpecialPowerDivisor;
    } else {
        power = (load<float>(record + kRecordPower) + kGeneralPowerOffset) / kPowerLimit;
        if (0.0f > power) return;
    }

    // Kicks from near the touchlines are boosted.
    float boost = 1.0f;
    if (std::fabs(load<float>(player + kPlayerX)) > kEdgeX) {
        boost = (std::fabs(load<float>(player + kPlayerX)) + -kEdgeX) * kEdgeBoostHalf / kPowerLimit;
        boost = boost + kEdgeBoostHalf;
    }
    power = power * boost;

    const bool mirrored = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0;
    const int32_t turnStep = special ? kTurnStepSpecial : kTurnStepGeneral;
    const float turn = static_cast<float>(mirrored ? turnStep : -turnStep);
    const uint32_t targetHeading = op_ftrc(turn * kTurnToHeading) + baseHeading;
    const int32_t error = static_cast<int16_t>(load<uint32_t>(record + kRecordHeading) - targetHeading);
    const int32_t closing = mirrored ? -error : error;

    const uint32_t row = kRateTable + (special ? kRowSpecial : kRowGeneral);
    const float step = special ? kSpecialStep : kGeneralStep;
    const auto gain = [&](uint32_t half, uint32_t index) { return load<float>(row + half + index); };

    // The accumulators and the spin the two halves share for kind 10 (the first accumulator is capped afterwards).
    const auto apply_special = [&](float sign, float ratio, float rampedPower, uint32_t half) {
        float spin = sign * rampedPower;
        spin = spin * gain(half, kGainSpin);
        spin = spin * kSpinScale;
        store<float>(record + kRecordSpin, spin);
        store<float>(record + kRecordAccumulatorB, load<float>(record + kRecordAccumulatorB) + step);
        store<float>(record + kRecordAccumulatorA,
                     gain(half, kGainAccumulator) * std::fabs(ratio) + load<float>(record + kRecordAccumulatorA));
        if (load<float>(record + kRecordAccumulatorA) > kPowerLimit) {
            store<float>(record + kRecordAccumulatorA, kPowerLimit);
        }
        const float push = -(sign * kHeadingKickSpecial);
        store<uint32_t>(record + kRecordHeading, (load<uint32_t>(record + kRecordHeading) + op_ftrc(push)) & 0xFFFF);
    };

    if (closing > 0) {
        const float ratio = static_cast<float>(clamp_error(error, kNearErrorLimit)) / kErrorScale * power;
        const float sign = ratio > 0.0f ? 1.0f : -1.0f;
        if (special) {
            // power + 0.408 clamped to 0..1. (The original also has a copy for a register that is always 1 here.)
            const float ramped = power + kPowerRamp;
            if (0.0f > ramped) {
                power = 0.0f;
            } else if (ramped > 1.0f) {
                power = 1.0f;
            } else {
                power = power + kPowerRamp;
            }
            apply_special(sign, ratio, power, kRowNear);
        } else {
            store<float>(record + kRecordSpin, gain(kRowNear, kGainSpin) * sign + load<float>(record + kRecordSpin));
            store<float>(record + kRecordAccumulatorB, load<float>(record + kRecordAccumulatorB) + step);
            store<float>(record + kRecordAccumulatorA,
                         load<float>(record + kRecordAccumulatorA) + gain(kRowNear, kGainAccumulator));
            const float push = -(sign * kHeadingKick);
            store<uint32_t>(record + kRecordHeading,
                            (load<uint32_t>(record + kRecordHeading) + op_ftrc(push)) & 0xFFFF);
            const float magnitude = 0.0f > ratio ? -ratio : ratio;
            const float turnOffset = magnitude * gain(kRowNear, kGainTurn) * kTurnToHeading;
            store<uint32_t>(record + kRecordTurnOffset,
                            static_cast<int16_t>(load<uint32_t>(record + kRecordTurnOffset) + op_ftrc(turnOffset)));
        }
        return;
    }

    // Past the target: for kind 10 the error is measured against a heading shifted by 4551 (mirrored the other way).
    int32_t farError = error;
    if (special) {
        const int32_t shift = mirrored ? -kMirrorShift : kMirrorShift;
        farError = static_cast<int16_t>(load<uint32_t>(record + kRecordHeading) - (baseHeading + shift));
    }
    const int32_t limit = special ? kErrorLimitSpecial : kErrorLimitGeneral;
    const float ratio = static_cast<float>(clamp_error(farError, limit)) / kErrorScale * power;
    const float sign = ratio > 0.0f ? 1.0f : -1.0f;
    if (special) {
        power = power + kPowerRamp;
        if (power > 1.0f) power = 1.0f;
        apply_special(sign, ratio, power, kRowFar);
    } else {
        store<float>(record + kRecordSpin, gain(kRowFar, kGainSpin) * sign + load<float>(record + kRecordSpin));
        store<float>(record + kRecordAccumulatorB, load<float>(record + kRecordAccumulatorB) + step);
        store<float>(record + kRecordAccumulatorA,
                     load<float>(record + kRecordAccumulatorA) + gain(kRowFar, kGainAccumulator));
        const float magnitude = 0.0f > ratio ? -ratio : ratio;
        const float turnOffset = magnitude * gain(kRowFar, kGainTurn) * kTurnToHeading;
        store<uint32_t>(record + kRecordTurnOffset,
                        static_cast<int16_t>(load<uint32_t>(record + kRecordTurnOffset) + op_ftrc(turnOffset)));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F8DD8, kick_steering, game::player::kick_steering)
