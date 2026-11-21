// Trigonometry on the game's binary angles.
//
// Angles are 16-bit binary angles: 65536 units per turn (0x4000 = 90 degrees),
// so they wrap exactly once per turn. The functions compute with the same
// single-precision operations, in the same order, as the original code, and
// therefore return bit-identical results - which the game's determinism
// (replays, the image/audio oracle) depends on.
#pragma once
#include <cstdint>

namespace vs2::game::math {

using BinaryAngle = uint16_t;
constexpr int32_t kQuarterTurn = 0x4000;
constexpr int32_t kHalfTurn = 0x8000;

float sin(BinaryAngle angle);
float cos(BinaryAngle angle);
// FLT_MAX at +-90 degrees.
float tan(BinaryAngle angle);
// Direction of (x, y) as a signed binary angle in [-0x8000, 0x8000], from a
// table of 15,001 arctangents; 0 for the null vector.
int32_t atan2(float y, float x);

}  // namespace vs2::game::math
