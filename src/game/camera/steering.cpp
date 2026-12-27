// Moving the camera: the aim target, and the steps of the look-at point and of the eye towards their targets.
#include <cmath>
#include <cstdint>

#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/fields.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kModeLong = 2;
constexpr uint32_t kModeShort = 3;
constexpr float kLongSteps = 50.0f;
constexpr float kMediumSteps = 20.0f;
constexpr float kShortSteps = 10.0f;
constexpr uint32_t kContextRules = 52;  // in the context: record whose halfword at +16 is the rules code
constexpr uint32_t kRulesOffset = 16;
constexpr int16_t kRulesFreeKick = 3;
constexpr uint32_t kContextBall = 24;  // in the context: record of the ball
constexpr uint32_t kBallOwnerFlag = 120;  // word at the ball record's first word's +120: 1 selects the clamp
constexpr uint32_t kBallSide = 32;  // float of the ball record: side sign
constexpr float kXLimitLow = -55.5f;  // the x clamp range (game values -55.5 and 55.5)
constexpr float kXLimitHigh = 55.5f;
constexpr uint32_t kLookAtStep = 60;                // x, y, z floats: the clamped displacement
constexpr uint32_t kLookAtClampTable = 0x0C12C1E0;     // parameter table handed to the clamp
constexpr uint32_t kEyeStep = 72;                   // x, y, z floats: the clamped displacement (+0x48, +0x4C, +0x50)
constexpr uint32_t kEyeClampTable = 0x0C12C1D0;        // parameter table handed to the clamp
constexpr float kTinyLimit = 0x1.0c6f7ap-20f;  // game value 9.99999997e-07 (states 10, 16, 5, 9)
constexpr float kNormalLimit = 0x1.47ae14p-2f;  // game value 0.319999993

// Parameter table.
constexpr uint32_t kLengthFactor = 0;  // float: the result is clamped to |d|^2 times this

constexpr uint32_t kGainAhead = 4;     // float: gain when v points along the pull
constexpr uint32_t kGainBehind = 8;    // float: gain when it points against it
constexpr uint32_t kDamping = 12;      // float: factor for v while d is within the limit
constexpr int8_t kKnownFramesBeforeDamping = 2;
constexpr float kMinSquaredLength = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)
constexpr float kMinLength = 0x1.a36e2ep-14f;         // game value 9.99999975e-05 (0x38D1B717)

// The length as the game computes it: zero below a tiny squared length.
float guarded_length(float squared) { return kMinSquaredLength > squared ? 0.0f : std::sqrt(squared); }

struct Vec3 {
    float x, y, z;
};

// v / |v|, or zero for a length not above kMinLength.
Vec3 unit_or_zero(Vec3 v, float length) {
    if (length > kMinLength) return {v.x / length, v.y / length, v.z / length};
    return {0.0f, 0.0f, 0.0f};
}

void scale_displacement(uint32_t outX, uint32_t outY, uint32_t outZ, float factor) {
    store<float>(outX, load<float>(outX) * factor);
    store<float>(outY, load<float>(outY) * factor);
    store<float>(outZ, load<float>(outZ) * factor);
}

}  // namespace

// Moves the camera's aim target to (x, y, z): immediately when no blend is active, otherwise one step along a blend
// from the stored start position (plus its offset) to the target, the step counter wrapping to zero (and the blend
// switching off) once it passes the blend's length. Finally the x coordinate is clamped to +-55.5, unless a hold is
// running (+92) and the rules or ball state say otherwise.
void set_aim_target(camera::CameraRecord& cam, float x, float y, float z, ContextPointer context) {
    const int8_t mode = static_cast<int8_t>(cam.blendMode);
    if (mode == 0) {
        cam.blendStart.x = x;
        cam.lookAtTarget.x = x;
        cam.blendStart.z = z;
        cam.lookAtTarget.z = z;
        cam.blendStart.y = y;
        cam.lookAtTarget.y = y;
    } else {
        float startX, startY, startZ, length;
        if (cam.blendMode != kModeShort) {
            startX = cam.blendStart.x + cam.offset.x;
            startZ = cam.blendStart.z + cam.offset.z;
            startY = cam.blendStart.y + cam.offset.y;
            length = cam.blendMode == kModeLong ? kLongSteps : kMediumSteps;
        } else {
            startX = cam.blendStart.x;
            startZ = cam.blendStart.z;
            startY = cam.blendStart.y;
            length = kShortSteps;
        }
        const float step = cam.blendStep;
        cam.lookAtTarget.x = ((length - step) * startX + x * step) / length;
        const float stepZ = cam.blendStep;
        cam.lookAtTarget.z = ((length - stepZ) * startZ + z * stepZ) / length;
        const float stepY = cam.blendStep;
        cam.lookAtTarget.y = ((length - stepY) * startY + y * stepY) / length;
        const float next = cam.blendStep + 1.0f;
        cam.blendStep = next;
        if (next > length) {
            cam.blendStep = 0.0f;
            cam.blendMode = 0;
        }
    }

    if (cam.holding != 0) {
        if (load<int16_t>(load<uint32_t>(context.address + kContextRules) + kRulesOffset) != kRulesFreeKick) return;
        const uint32_t ball = load<uint32_t>(context.address + kContextBall);
        if (load<uint32_t>(load<uint32_t>(ball) + kBallOwnerFlag) != 1) return;
        const float side = load<float>(load<uint32_t>(context.address + kContextBall) + kBallSide);
        const uint32_t selected = side > 0.0f ? 0u : 1u;
        if (selected != 1) return;
    }
    const float low = kXLimitLow;
    const float high = kXLimitHigh;
    float clamped;
    if (low > high) {
        const float current = cam.lookAtTarget.x;
        if (high > current) {
            clamped = high;
        } else if (current > low) {
            clamped = low;
        } else {
            clamped = cam.lookAtTarget.x;
        }
    } else {
        const float current = cam.lookAtTarget.x;
        if (low > current) {
            clamped = low;
        } else if (cam.lookAtTarget.x > high) {
            clamped = high;
        } else {
            clamped = cam.lookAtTarget.x;
        }
    }
    cam.lookAtTarget.x = clamped;
}

// When the "known" byte is below 2 the displacement is cleared and the position set to the target. The
// displacement (target - position) is clamped to `limit` by camera_steer_step and added to the position.
void step_aim(camera::CameraRecord& cam, float limit) {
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
    call::camera_steer_step(cam, kLookAtClampTable, address_of(cam) + kLookAtStep, address_of(cam) + kLookAtStep + 4,
                            limit, dx, dy, dz,
                            address_of(cam) + kLookAtStep + 8);
    cam.lookAt.x = cam.lookAt.x + cam.lookAtStep.x;
    cam.lookAt.y = cam.lookAt.y + cam.lookAtStep.y;
    cam.lookAt.z = cam.lookAt.z + cam.lookAtStep.z;
}

// Applies the displacement towards the target: when the "known" byte is below 2 the previous position is first set
// to the target (and the displacement cleared); the displacement (target - previous) is clamped to a limit that is
// tiny for states 5, 9, 10 and 16 and about 0.32 otherwise, and the clamped vector is added to the previous
// position.
void step_eye(camera::CameraRecord& cam) {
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
    call::camera_steer_step(cam, kEyeClampTable, address_of(cam) + kEyeStep, address_of(cam) + kEyeStep + 4,
                            limit, dx, dy, dz,
                            address_of(cam) + kEyeStep + 8);
    cam.eye.x = cam.eye.x + cam.eyeStep.x;
    cam.eye.y = cam.eye.y + cam.eyeStep.y;
    cam.eye.z = cam.eye.z + cam.eyeStep.z;
}

// camera_steer_step @0C07A590.
void steer_step(camera::CameraRecord& cam, uint32_t table, uint32_t outX, uint32_t outY,
                        float limit, float dx, float dy,
                        float dz, uint32_t outZ) {
    const float length = guarded_length(dz * dz + (dx * dx + dy * dy));
    if (!(length > limit)) {
        float factor = 0.0f;
        if (cam.targetKnownFrames >= kKnownFramesBeforeDamping) {
            factor = load<float>(table + kDamping);
        } else {
            cam.targetKnownFrames = cam.targetKnownFrames + 1;
        }
        scale_displacement(outX, outY, outZ, factor);
        return;
    }

    // The point the displacement is pulled to: d shortened by the limit.
    const float excess = length - limit;
    const Vec3 pull = {dx / length * excess, dy / length * excess, dz / length * excess};
    const Vec3 v = {load<float>(outX), load<float>(outY), load<float>(outZ)};
    const float vLength = guarded_length(v.z * v.z + (v.x * v.x + v.y * v.y));
    const Vec3 toPull = {pull.x - v.x, pull.y - v.y, pull.z - v.z};

    // Direction of v, from the stored values read again.
    Vec3 direction = {0.0f, 0.0f, 0.0f};
    if (vLength > kMinLength) {
        direction = {load<float>(outX) / vLength, load<float>(outY) / vLength, load<float>(outZ) / vLength};
    }
    const float gap = guarded_length(toPull.z * toPull.z + (toPull.x * toPull.x + toPull.y * toPull.y));
    const Vec3 pullDirection = unit_or_zero(toPull, gap);

    const float cosine =
        pullDirection.z * direction.z + (pullDirection.x * direction.x + direction.y * pullDirection.y);
    const float gain = load<float>(table + (0.0f > cosine ? kGainBehind : kGainAhead));
    const float meanGain = (load<float>(table + kGainAhead) + load<float>(table + kGainBehind)) * 0.5f;
    const float magnitude = std::fabs(cosine);
    const float blendedGain = gain * magnitude + (-magnitude + 1.0f) * meanGain;
    const float squaredLength = length * length;
    const float wanted = blendedGain * squaredLength;
    const float step = wanted > gap ? gap : wanted;
    store<float>(outX, step * pullDirection.x + load<float>(outX));
    store<float>(outY, step * pullDirection.y + load<float>(outY));
    store<float>(outZ, step * pullDirection.z + load<float>(outZ));

    const float maxLength = squaredLength * load<float>(table + kLengthFactor);
    const float x = load<float>(outX), y = load<float>(outY), z = load<float>(outZ);
    const float newLength = guarded_length(z * z + (x * x + y * y));
    if (newLength > maxLength) scale_displacement(outX, outY, outZ, maxLength / newLength);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C079B6A, camera_set_aim_target, game::camera::set_aim_target)
VS2_GAME_FUNCTION(0x0C079E64, camera_step_aim, game::camera::step_aim)
VS2_GAME_FUNCTION(0x0C07A2A8, camera_step_eye, game::camera::step_eye)
VS2_GAME_FUNCTION(0x0C07A590, camera_steer_step, game::camera::steer_step)
