// The displacement step shared by player_step_toward_target_limited and player_step_toward_target_clamped.
//
// The requested displacement d (the vector to the target) is allowed up to `limit`; the part beyond it, along d,
// is where the tracked displacement v (three floats the caller points at) is pulled to. v moves towards that point
// by a step that grows with |d|^2 and with how well v already points the same way (two gains from the parameter
// table, blended by the cosine between the directions), and is finally clamped to |d|^2 times the table's length
// factor. While d is within the limit, v is cleared for the first two frames after the target became known and
// then damped by the table's factor.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTargetKnownFrames = 95;  // s8 in the player record: frames since the target became known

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

// vec_clamp_length3 @0C07A590. `outZ` is the fifth integer argument, passed on the stack.
void clamp_displacement(uint32_t player, uint32_t table, uint32_t outX, uint32_t outY, float limit, float dx, float dy,
                        float dz) {
    const uint32_t outZ = stack_argument(0);
    const float length = guarded_length(dz * dz + (dx * dx + dy * dy));
    if (!(length > limit)) {
        float factor = 0.0f;
        if (load<int8_t>(player + kTargetKnownFrames) >= kKnownFramesBeforeDamping) {
            factor = load<float>(table + kDamping);
        } else {
            store<int8_t>(player + kTargetKnownFrames, load<int8_t>(player + kTargetKnownFrames) + 1);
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

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A590, vec_clamp_length3, game::player::clamp_displacement)
