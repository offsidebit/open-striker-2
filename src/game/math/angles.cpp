// Binary-angle helpers: inverse trigonometry, polar offsets, rotations by an angle, the tangent of half an angle and
// the signed read of an object angle. Angles are 16-bit binary angles (65536 units per turn, see trig.h).
#include <cmath>
#include <cstdint>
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

// Tangent of half of a binary angle.
float math_tan_half_angle(uint32_t angle) { return tan(static_cast<BinaryAngle>(angle >> 1)); }

// Reads a 16-bit angle through the context object's first virtual method (result sign-extended from 16 bits) and
// folds it into [-0x8000, 0x8000]: angles in the second quadrant are mirrored about 0x8000 and anything left
// above 0xC000 wraps down by a full turn.
int32_t math_read_angle_signed(ContextPointer object) {
    constexpr int32_t kQuarter = 0x4000, kThreeQuarters = 0xC000, kHalf = 0x8000, kThreeHalves = 0x18000;
    constexpr int32_t kTurn = 0x10000;
    GuestFrame frame(4);  // pr
    int32_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(object.address), object));
    if (angle > kQuarter && !(angle >= kThreeQuarters)) angle = (angle > kHalf ? kThreeHalves : kHalf) - angle;
    if (angle > kThreeQuarters) angle -= kTurn;
    return angle;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C026F40, math_asin_u16, game::math::asin_u16)
VS2_GAME_FUNCTION(0x0C026FC0, math_atan_u16, game::math::atan_u16)
VS2_GAME_FUNCTION(0x0C0A46E0, math_offset_point_by_angle, game::math::offset_point_by_angle)
VS2_GAME_FUNCTION(0x0C0E4EF8, math_polar_offset16, game::math::polar_offset16)
VS2_GAME_FUNCTION(0x0C109EB0, vec_rotate2_angle, game::math::vec_rotate2_angle)
VS2_GAME_FUNCTION(0x0C0F9320, math_tan_half_angle, game::math::math_tan_half_angle)
VS2_GAME_FUNCTION(0x0C10996E, math_read_angle_signed, game::math::math_read_angle_signed)
