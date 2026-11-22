// Angle and segment helpers built on the lower-level math routines.
#include "abi.h"
#include "guest.h"
#include "trig.h"

namespace vs2::game::math {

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

// Calls the segment intersection routine (the eight floats are the segment coordinates it takes) with a scratch
// pair of outputs; returns 1 when the routine's result is non-zero, else 0.
int32_t math_segment_hit_bool(float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11) {
    constexpr uint32_t kSegmentIntersection = 0x0C109D98;
    constexpr uint32_t kScratchBytes = 8, kSecondOutput = 4;
    GuestFrame frame(4 + kScratchBytes);  // pr and the two output words
    const int32_t hit = call_game<int32_t>(kSegmentIntersection, frame[0], frame[kSecondOutput], f4, f5, f6, f7, f8,
                                           f9, f10, f11);
    return hit != 0 ? 1 : 0;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0F9320, math_tan_half_angle, game::math::math_tan_half_angle)
VS2_GAME_FUNCTION(0x0C10996E, math_read_angle_signed, game::math::math_read_angle_signed)
VS2_GAME_FUNCTION(0x0C109D76, math_segment_hit_bool, game::math::math_segment_hit_bool)
