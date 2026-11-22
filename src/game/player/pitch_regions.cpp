// Region tests on the pitch plane (x, z): the side rectangle and the corner zone. What they stand for in the game is not
// known.
#include <cmath>
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
// True when (x, z) lies in the band 38.57 <= |x| <= 52.2 with |z| <= 17.6 (a rectangle off the pitch centre; what it
// stands for in the game is not known).
bool in_side_rectangle(float x, float z) {
    constexpr float kInnerX = 38.56999969482422f;
    constexpr float kHalfWidthZ = 17.599998474121094f;
    constexpr float kOuterX = 52.19999694824219f;
    if (kInnerX > std::fabs(x)) return false;
    if (std::fabs(z) > kHalfWidthZ) return false;
    return !(std::fabs(x) > kOuterX);
}

// Corner-shaped region test: |x| >= 45.013, |z| >= 9.1 and |x| not beyond a limit that shrinks linearly with |z|
// (52.5 - (|z| + 3.785) * 0.198).
bool in_corner_zone(float x, float z) {
    constexpr float kMinX = 45.01287841796875f;
    constexpr float kMinZ = 9.09999942779541f;
    constexpr float kZOffset = 3.7849998474121094f;
    constexpr float kSlope = 0.19815059006214142f;
    constexpr float kMaxX = 52.5f;
    const float absX = std::fabs(x);
    const float absZ = std::fabs(z);
    if (kMinX > absX) return false;
    if (kMinZ > absZ) return false;
    const float shifted = absZ + kZOffset;
    const float limit = kMaxX - shifted * kSlope;
    return !(limit > absX);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A206C, player_in_side_rectangle, game::player::in_side_rectangle)
VS2_GAME_FUNCTION(0x0C0A487A, player_in_corner_zone, game::player::in_corner_zone)
