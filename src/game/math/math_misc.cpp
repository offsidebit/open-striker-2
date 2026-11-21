// Assorted math helpers: inverse trigonometry on binary angles, rotations and offsets by an angle, and small
// float utilities. Angles are 16-bit binary angles (65536 units per turn, see trig.h).
#include <cmath>
#include <cstring>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "math/trig.h"

namespace vs2::game::math {
namespace {

// 2*pi as the game stores it (0x40C90FDA), and the units of a full turn.
constexpr float kTwoPi = 0x1.921FB4p+2f;
constexpr float kUnitsPerTurn = 65536.0f;
constexpr uint32_t kAngleMask = 0xFFFF;

// sin and cos of a binary angle, as the SH-4's fsca instruction computes them: the angle is taken modulo one
// turn and evaluated in double precision, then rounded to single.
struct SinCos {
    float sin, cos;
};
SinCos sin_cos_fsca(uint32_t angle) {
    const double radians = static_cast<double>(angle & kAngleMask) * (2.0 * 3.14159265358979323846 / 65536.0);
    return {static_cast<float>(std::sin(radians)), static_cast<float>(std::cos(radians))};
}

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

}  // namespace

// Arctangent as a 16-bit angle in [-0x4000, 0x4000] (wrapped to 16 bits). |x| > 1 is folded with 1/x; the
// arctangent of the folded value comes from the continued fraction
//     z / (1 + 1*z^2 / (3 + 4*z^2 / (5 + ... + 169*z^2 / 27)))
// evaluated from the innermost term (13) outwards, then scaled to binary angle units.
int32_t atan_u16(float x) {
    constexpr int32_t kTerms = 13;
    constexpr float kRounding = 0.5f;
    constexpr uint32_t kQuarterTurnAngle = 0x4000, kThreeQuarterTurnAngle = 0xC000;
    const float z = std::fabs(x) > 1.0f ? 1.0f / x : x;
    float tail = 0.0f;
    for (int32_t k = kTerms; k >= 1; --k) {
        const float odd = static_cast<float>(2 * k) + tail;
        float numerator = static_cast<float>(k) * static_cast<float>(k);
        numerator *= z;
        numerator *= z;
        tail = numerator / (odd + 1.0f);
    }
    const float radians = z / (tail + 1.0f);
    const float units = (radians + kTwoPi) * kUnitsPerTurn / kTwoPi + kRounding;
    const uint32_t angle = op_ftrc(units) & kAngleMask;
    if (x > 1.0f) return static_cast<uint16_t>(kQuarterTurnAngle - angle);
    if (-1.0f > x) return static_cast<uint16_t>(kThreeQuarterTurnAngle - angle);
    return static_cast<int32_t>(angle);
}

// Arcsine of x in [-1, 1] as a 16-bit angle, through atan(x / sqrt(1 - x^2)); 0 outside [-1, 1].
int32_t asin_u16(float x) {
    if (std::fabs(x) > 1.0f) return 0;
    const float root = std::sqrt(1.0f - x * x);
    if (root != 0.0f) return atan_u16(x / root);
    return x > 0.0f ? 0x4000 : 0xC000;  // x = +-1: a quarter turn either way
}

// out = (base_a + radius * sin(angle), base_b + radius * cos(angle)): the point at distance `radius` and heading
// `angle` from (base_a, base_b).
void polar_offset16(uint32_t angle, uint32_t outA, uint32_t outB, float baseA, float baseB, float radius) {
    const SinCos sc = sin_cos_fsca(angle);
    store<float>(outA, radius * sc.sin + baseA);
    store<float>(outB, radius * sc.cos + baseB);
}

// Rotates the 2-vector `in` by a binary angle into `out` (they may be the same vector):
// out = (c x + s y, c y - s x).
void vec_rotate2_angle(uint32_t out, uint32_t in, uint32_t angle) {
    const SinCos sc = sin_cos_fsca(angle);
    const gfx::Float3 result(out), source(in);
    result.set_x(source.x());
    result.set_y(source.y());
    const float x = result.x();
    const float y = result.y();
    const float rotatedX = sc.cos * x + y * sc.sin;
    const float rotatedY = sc.cos * y + -(x * sc.sin);
    result.set_x(rotatedX);
    result.set_y(rotatedY);
}

// Moves the point (x, y) by `distance` along the heading of an object: the angle is the word at +0x84 of the
// record that the object points to at +4.
void offset_point_by_angle(uint32_t object, uint32_t outX, uint32_t outY, float x, float y, float distance) {
    constexpr uint32_t kHeadingRecord = 4, kHeadingAngle = 0x84;
    const uint32_t angle = load<uint32_t>(load<uint32_t>(object + kHeadingRecord) + kHeadingAngle);
    const SinCos sc = sin_cos_fsca(angle);
    const float dx = sc.sin * distance;
    const float dy = sc.cos * distance;
    store<float>(outX, x + dx);
    store<float>(outY, y + dy);
}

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

// out = a + b for 2-vectors.
void vec_add2(uint32_t out, uint32_t a, uint32_t b) {
    const gfx::Float3 first(a), second(b), sum(out);
    sum.set_x(first.x() + second.x());
    sum.set_y(first.y() + second.y());
}

// Copies the three words at +0x30, +0x34 and +0x38 of a record to three output addresses.
void vec_copy_xyz_0x30(uint32_t record, uint32_t outX, uint32_t outY, uint32_t outZ) {
    constexpr uint32_t kVector = 0x30;
    const gfx::Float3 vector(record + kVector);
    store<uint32_t>(outX, vector.x_bits());
    store<uint32_t>(outY, vector.y_bits());
    store<uint32_t>(outZ, vector.z_bits());
}

// Index of the smallest of `count` floats (the first one among equals; 0 when count <= 1).
int32_t argmin_float(uint32_t array, int32_t count) {
    if (count <= 1) return 0;
    float smallest = load<float>(array);
    int32_t index = 0;
    for (int32_t i = 1; i < count; ++i) {
        const float candidate = load<float>(array + 4 * i);
        if (smallest > candidate) {
            smallest = candidate;
            index = i;
        }
    }
    return index;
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

VS2_GAME_FUNCTION(0x0C026F40, math_asin_u16, game::math::asin_u16)
VS2_GAME_FUNCTION(0x0C026FC0, math_atan_u16, game::math::atan_u16)
VS2_GAME_FUNCTION(0x0C072CC0, math_is_nan, game::math::is_nan)
VS2_GAME_FUNCTION(0x0C07A452, math_clamp_offset_float, game::math::clamp_offset_float)
VS2_GAME_FUNCTION(0x0C0A46E0, math_offset_point_by_angle, game::math::offset_point_by_angle)
VS2_GAME_FUNCTION(0x0C0DA2FA, math_sum_series, game::math::sum_series)
VS2_GAME_FUNCTION(0x0C0E4EF8, math_polar_offset16, game::math::polar_offset16)
VS2_GAME_FUNCTION(0x0C109950, vec_copy_xyz_0x30, game::math::vec_copy_xyz_0x30)
VS2_GAME_FUNCTION(0x0C109E9C, vec_add2, game::math::vec_add2)
VS2_GAME_FUNCTION(0x0C109EB0, vec_rotate2_angle, game::math::vec_rotate2_angle)
VS2_GAME_FUNCTION(0x0C109F00, math_argmin_float, game::math::argmin_float)
VS2_GAME_FUNCTION(0x0C10A02A, math_lerp_frac16, game::math::lerp_frac16)
