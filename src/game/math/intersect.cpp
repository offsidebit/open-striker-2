// Intersection of two line segments in the plane (used by the pitch and collision hit tests), and the boolean form of that test.
#include "abi.h"
#include "guest.h"

namespace vs2::game::math {

// Intersects segment P1-P2 with segment Q1-Q2. The lines are written in slope form, y = y0 + slope * (x - x0);
// a vertical segment (dx == 0) takes the other segment's slope at its x instead. Returns 0 when both segments are
// vertical, when the slopes are equal, or when the intersection's x lies outside either segment's x range;
// otherwise writes the intersection to (outX, outY) and returns 1.
//
// Order and asymmetries follow the original exactly: both slopes are divided out before their segment's dx is
// tested (so a zero dx divides by zero first), and the range test is lo1 > x, !(hi1 > x), lo2 > x, x > hi2 -
// strict on the first segment's upper end only, and false for NaN in every comparison.
int32_t segment_intersection(uint32_t outX, uint32_t outY, float x1, float y1, float x2, float y2, float x3, float y3,
                             float x4, float y4) {
    const float dx1 = x1 - x2;
    const float dy1 = y1 - y2;
    const float dy2 = y3 - y4;
    const float dx2 = x3 - x4;
    const float slope2 = dy2 / dx2;

    float x, y;
    if (dx1 == 0.0f) {
        if (dx2 == 0.0f) return 0;
        x = x1;
        y = slope2 * (x1 - x3) + y3;
    } else {
        const float slope1 = dy1 / dx1;
        if (dx2 == 0.0f) {
            x = x3;
        } else {
            if (slope1 == slope2) return 0;
            float numerator = x1 * slope1;
            numerator -= x3 * slope2;
            numerator -= y1;
            numerator += y3;
            x = numerator / (slope1 - slope2);
        }
        y = slope1 * (x - x1) + y1;
    }

    const bool firstDescending = x1 > x2;
    const float lo1 = firstDescending ? x2 : x1;
    const float hi1 = firstDescending ? x1 : x2;
    const bool secondDescending = x3 > x4;
    const float hi2 = secondDescending ? x3 : x4;
    const float lo2 = secondDescending ? x4 : x3;

    if (lo1 > x) return 0;
    if (!(hi1 > x)) return 0;
    if (lo2 > x) return 0;
    if (x > hi2) return 0;
    store<float>(outX, x);
    store<float>(outY, y);
    return 1;
}

// Whether the point P lies strictly inside the triangle ABC (either winding). The three edge products are the z
// components of cross products of the point-to-vertex vectors:
//     ab = (P - B) x (A - P),  ac = (P - A) x (C - P),  bc = (P - B) x (C - P).
// A zero `ab` gives 0. A zero `ac` falls back to the sign of the dot product (C - P) . (P - A) (1 when negative,
// P between A and C); otherwise a zero `bc` gives 0, and the point is inside when all three have the same strict
// sign. Every comparison is the original's (false for NaN).
int32_t point_in_triangle(float px, float py, float ax, float ay, float bx, float by, float cx, float cy) {
    // The original builds these differences in a stack frame (with a z of -1 it never reads).
    const float pbX = px - bx, pbY = py - by;  // P - B
    const float apX = ax - px, apY = ay - py;  // A - P
    const float paX = px - ax, paY = py - ay;  // P - A
    const float cpX = cx - px, cpY = cy - py;  // C - P

    const float ab = pbX * apY - pbY * apX;
    const float ac = paX * cpY - paY * cpX;
    const float bc = pbX * cpY - pbY * cpX;
    if (ab == 0.0f) return 0;
    if (ac == 0.0f) {
        const float dot = cpX * paX + paY * cpY;
        return 0.0f > dot ? 1 : 0;
    }
    if (bc == 0.0f) return 0;
    if (0.0f > ab && 0.0f > ac && 0.0f > bc) return 1;
    if (!(ab > 0.0f)) return 0;
    if (!(ac > 0.0f)) return 0;
    if (!(bc > 0.0f)) return 0;
    return 1;
}

// Calls the segment intersection routine (the eight floats are the segment coordinates it takes) with a scratch
// pair of outputs; returns 1 when the routine's result is non-zero, else 0.
int32_t math_segment_hit_bool(float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11) {
    constexpr uint32_t kSegmentIntersection = 0x0C109D98;
    constexpr uint32_t kScratchBytes = 8, kSecondOutput = 4;
    GuestFrame frame(4 + kScratchBytes);  // pr and the two output words
    const int32_t hit =
        call_game<int32_t>(kSegmentIntersection, frame[0], frame[kSecondOutput], f4, f5, f6, f7, f8, f9, f10, f11);
    return hit != 0 ? 1 : 0;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C109D98, math_segment_intersection, game::math::segment_intersection)
VS2_GAME_FUNCTION(0x0C109AF4, math_point_in_triangle, game::math::point_in_triangle)
VS2_GAME_FUNCTION(0x0C109D76, math_segment_hit_bool, game::math::math_segment_hit_bool)
