// player_approach_angle_and_step: an object that settles over the first 90 frames of the clock (its point +36..+44
// and its pitch +88), turns its heading +196 toward one side until frame 175 and steps along that heading.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {

// Before clock frame 90 (+32) the point +36, +40, +44 approaches (0, 1.2, 0) by math_clamp_offset_float steps and
// the pitch +88 is -5.5 + 0.0014 * (90 - frame)^2, at most 6. Before frame 175 the heading +196 turns 64 a frame
// (math_approach_angle16, by 46) toward +64 or -64 by the control record's byte +8. The speed +124 approaches 13; the
// object is placed at its point, stepped (player_step_toward_target_limited, 0.01), and given the velocity
// (+48 = +24 - sin * speed, +52 = tan(pitch + 6 degrees in 1/65536 turn) * speed, +56 = 1.0 * cos * speed + +32)
// before player_step_toward_target_clamped.
void approach_angle_and_step(uint32_t object, ContextPointer context) {
    constexpr uint32_t kClampOffset = 0x0C07A452;    // math_clamp_offset_float(value, target, step) -> float
    constexpr uint32_t kApproachAngle = 0x0C07A474;  // math_approach_angle16(current, target, step) -> angle
    constexpr uint32_t kTan = 0x0C027970;            // math_tan_u16(angle) -> float
    constexpr uint32_t kSetPosition = 0x0C079B6A;    // player_set_position(player, x, y, z)
    constexpr uint32_t kStepLimited = 0x0C079E64;    // player_step_toward_target_limited(player, limit)
    constexpr uint32_t kStepClamped = 0x0C07A2A8;    // player_step_toward_target_clamped(player)
    constexpr uint32_t kCtxControl = 24, kCtxClock = 52, kClockFrames = 32, kControlSide = 8;
    constexpr uint32_t kX = 36, kY = 40, kZ = 44, kPitch = 88, kHeading = 196, kSpeed = 124;
    constexpr uint32_t kBaseX = 24, kBaseZ = 32, kVelocityX = 48, kVelocityY = 52, kVelocityZ = 56;
    constexpr int32_t kSettleFrames = 90, kTurnFrames = 175;
    constexpr int32_t kTurnTarget = 64, kTurnStep = 46;
    const float kStepX = 0x1.d9d344p-8f;        // 0.00723 (0x3BECE9A2)
    const float kStepY = 0x1.22fad6p-8f;        // 0.00444 (0x3B917D6B)
    const float kStepZ = 0x1.355474p-7f;        // 0.00944 (0x3C1AAA3A)
    const float kRestY = 0x1.333332p+0f;        // 1.2 (0x3F999999)
    const float kPitchCurve = 0x1.6f0068p-10f;  // 0.0014 (0x3AB78034)
    const float kSpeedStep = 0x1.58ed22p-6f;    // 0.0210526 (0x3CAC7691)
    const float kDegreeUnits = 0x1.6c16c0p+7f;  // 182.04443 = 65536 / 360 (0x43360B60)
    constexpr float kPitchStart = -5.5f, kPitchLimit = 6.0f, kRestSpeed = 13.0f, kStepLimit = 0.01f;
    const GuestFrame frame(24);   // r13, fr14, fr15, pr and the sine/cosine pair
    const auto clockFrames = [&] {
        return load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockFrames);
    };
    const auto clamp = [&](uint32_t field, float target, float step) {
        store<float>(object + field, call_game<float>(kClampOffset, load<float>(object + field), target, step));
    };

    if (clockFrames() < kSettleFrames) {
        clamp(kX, 0.0f, kStepX);
        clamp(kY, kRestY, kStepY);
        clamp(kZ, 0.0f, kStepZ);
        const float left = static_cast<float>(kSettleFrames - clockFrames());
        const float pitch = kPitchCurve * (left * left) + kPitchStart;
        store<float>(object + kPitch, pitch);
        if (pitch > kPitchLimit) store<float>(object + kPitch, kPitchLimit);
    }
    const uint8_t side = load<uint8_t>(load<uint32_t>(context.address + kCtxControl) + kControlSide);
    const int32_t turnTarget = side == 1 ? kTurnTarget : -kTurnTarget;
    if (clockFrames() < kTurnFrames)
        store<uint32_t>(object + kHeading,
                        call_game<uint32_t>(kApproachAngle, load<uint32_t>(object + kHeading), turnTarget, kTurnStep));
    clamp(kSpeed, kRestSpeed, kSpeedStep);
    const uint32_t pitchAngle = op_ftrc((load<float>(object + kPitch) + kPitchLimit) * kDegreeUnits);
    const float slope = call_game<float>(kTan, static_cast<int32_t>(static_cast<int16_t>(pitchAngle)));
    call_game(kSetPosition, object, load<float>(object + kX), load<float>(object + kY), load<float>(object + kZ));
    call_game(kStepLimited, object, kStepLimit);

    const math::SineCosine heading = math::fsca_sin_cos(load<uint32_t>(object + kHeading));
    store<float>(frame[0], heading.sin);
    store<float>(frame[4], heading.cos);
    store<float>(object + kVelocityX, load<float>(object + kBaseX) - load<float>(object + kSpeed) * load<float>(frame[0]));
    store<float>(object + kVelocityZ,
                 1.0f * (load<float>(object + kSpeed) * load<float>(frame[4])) + load<float>(object + kBaseZ));
    store<float>(object + kVelocityY, slope * load<float>(object + kSpeed));
    call_game(kStepClamped, object);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C077D8C, player_approach_angle_and_step, game::player::approach_angle_and_step)
