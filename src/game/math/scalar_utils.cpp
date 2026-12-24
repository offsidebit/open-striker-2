// Small scalar helpers: series sum, NaN test, offset clamp, smallest-element search and a 16-bit fraction lerp.
#include <cmath>
#include <vector>
#include <cstdint>
#include <cstring>
#include "abi.h"
#include "guest.h"

namespace vs2::game::math {

// Sum of step * i for i = 1..count (0 when count <= 0), accumulated by repeated addition in 32 bits.
int32_t sum_series(int32_t count, int32_t step) {
    uint32_t sum = 0, term = static_cast<uint32_t>(step);
    for (int32_t i = 1; i <= count; ++i) {
        sum += term;
        term += static_cast<uint32_t>(step);
    }
    return static_cast<int32_t>(sum);
}

// 1 when the float's exponent is all ones and its mantissa is non-zero. The mantissa test ignores bit 22, the
// quiet-NaN bit, so the test is on the low 22 bits only.
int32_t is_nan(float value) {
    constexpr uint32_t kExponent = 0x7F800000, kMantissaBelowQuietBit = 0x003FFFFF;
    const uint32_t bits = float_bits(value);
    return (bits & kExponent) == kExponent && (bits & kMantissaBelowQuietBit) != 0;
}

// Moves `value` to within `limit` of `target`: unchanged when it already is, else target +- limit on its side.
float clamp_offset_float(float target, float value, float limit) {
    const float difference = value - target;
    if (limit > std::fabs(difference)) return value;
    return difference > 0.0f ? target + limit : target - limit;
}

// Index of the smallest of `count` floats (the first one among equals; 0 when count <= 1).
int32_t argmin(const float* values, int32_t count) {
    if (count <= 1) return 0;
    float smallest = values[0];
    int32_t index = 0;
    for (int32_t i = 1; i < count; ++i) {
        const float candidate = values[i];
        if (smallest > candidate) {
            smallest = candidate;
            index = i;
        }
    }
    return index;
}

int32_t argmin_float(uint32_t array, int32_t count) {
    if (count <= 1) return 0;
    std::vector<float> values(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i) values[i] = load<float>(array + 4 * i);
    return argmin(values.data(), count);
}

// Linear interpolation from `from` to `to` by |fraction| (taken modulo 65536) / 32767.
float lerp_frac16(int32_t fraction, float from, float to) {
    constexpr float kFullFraction = 32767.0f;
    const uint32_t magnitude = static_cast<uint16_t>(fraction >= 0 ? fraction : 0u - static_cast<uint32_t>(fraction));
    const float t = static_cast<float>(static_cast<int32_t>(magnitude)) / kFullFraction;
    const float delta = to - from;
    return delta * t + from;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C072CC0, math_is_nan, game::math::is_nan)
VS2_GAME_FUNCTION(0x0C07A452, math_clamp_offset_float, game::math::clamp_offset_float)
VS2_GAME_FUNCTION(0x0C0DA2FA, math_sum_series, game::math::sum_series)
VS2_GAME_FUNCTION(0x0C109F00, math_argmin_float, game::math::argmin_float)
VS2_GAME_FUNCTION(0x0C10A02A, math_lerp_frac16, game::math::lerp_frac16)
