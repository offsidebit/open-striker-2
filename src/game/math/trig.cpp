// Trigonometry on binary angles (see trig.h).
#include "math/trig.h"

#include <cfloat>
#include <cmath>

#include "abi.h"
#include "last_float.h"

namespace vs2::game::math {
namespace {

// 2*pi and pi/2 exactly as the game stores them (0x40C90FDA, 0x3FC90FDA):
// one unit in the last place below the nearest float, which matters for
// bit-identical results.
constexpr float kTwoPi = 0x1.921FB4p+2f;
constexpr float kHalfPi = 0x1.921FB4p+0f;
constexpr float kUnitsPerTurn = 65536.0f;

float to_radians(BinaryAngle angle) { return static_cast<float>(angle) * kTwoPi / kUnitsPerTurn; }

// tan(t) for |t| <= pi/4 as the continued fraction
//     t / (1 - t^2 / (3 - t^2 / (5 - ... - t^2 / lastOdd)))
// evaluated from the innermost term outwards.
float tan_continued_fraction(float t, int lastOdd) {
    const float t2 = t * t;
    float tail = 0.0f;
    for (int k = lastOdd; k >= 3; k -= 2) tail = t2 / (static_cast<float>(k) - tail);
    return t / (1.0f - tail);
}

// Arctangent table: entry i is atan(i / 15000) as a binary angle, i = 0..15000.
constexpr uint32_t kArctanTable = 0x0C18B100;
constexpr float kArctanSteps = 15000.0f;

// atan(small / large) for 0 <= small <= large, large > 0.
int32_t arctan_from_table(float small, float large) {
    const int32_t index = static_cast<int32_t>(small * kArctanSteps / large);
    return static_cast<int16_t>(R16(kArctanTable + 2 * index));
}

}  // namespace

float sin(BinaryAngle angle) {
    // Write angle = 2 * (t + n * pi/2) with |t| <= pi/4; then
    // sin(angle) = (-1)^n * sin(2t) and sin(2t) = 2 tan t / (1 + tan^2 t).
    const float half = to_radians(angle) / 2.0f;
    const int32_t n = static_cast<int32_t>(half / kHalfPi + 0.5f);
    const float t = half - static_cast<float>(n) * kHalfPi;
    const float tanT = tan_continued_fraction(t, 11);
    const float sin2t = (tanT * 2.0f) / (tanT * tanT + 1.0f);
    return (n & 1) ? -sin2t : sin2t;
}

float cos(BinaryAngle angle) {
    // Cosine is even: fold into [0, half turn]; then cos(a) = sin(quarter turn - a).
    const uint32_t folded = angle > kHalfTurn ? 0x10000u - angle : angle;
    return sin(static_cast<BinaryAngle>(kQuarterTurn - folded));
}

float tan(BinaryAngle angle) {
    if ((angle & 0x7FFF) == kQuarterTurn) return FLT_MAX;
    // angle = t + n * pi/2 with |t| <= pi/4: tan(angle) = tan t, or -1 / tan t for odd n.
    const float radians = to_radians(angle);
    const int32_t n = static_cast<int32_t>(radians / kHalfPi + 0.5f);
    const float t = radians - static_cast<float>(n) * kHalfPi;
    const float tanT = tan_continued_fraction(t, 13);
    if ((n & 1) == 0) return tanT;
    return tanT == 0.0f ? FLT_MAX : -1.0f / tanT;
}

int32_t atan2(float y, float x) {
    set_last_float(y);
    const float ay = std::fabs(y), ax = std::fabs(x);
    int32_t angle;
    if (ay > ax) {
        angle = kQuarterTurn - arctan_from_table(ax, ay);   // steeper than 45 degrees
    } else if (ax == 0.0f) {
        return 0;                                           // null vector
    } else {
        angle = arctan_from_table(ay, ax);
    }
    if (x < 0.0f) angle = kHalfTurn - angle;
    if (y < 0.0f) angle = -angle;
    return angle;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0276B0, math_sin_u16, game::math::sin)
VS2_GAME_FUNCTION(0x0C027130, math_cos_u16, game::math::cos)
VS2_GAME_FUNCTION(0x0C027970, math_tan_u16, game::math::tan)
VS2_GAME_FUNCTION(0x0C05ABE0, math_atan2_fixed, game::math::atan2)
