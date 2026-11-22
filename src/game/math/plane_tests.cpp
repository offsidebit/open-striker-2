// Two tests on the ground plane (x, z) used by the player code: whether two segments cross, and whether a point
// lies in a viewer's distance band and sector.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::math {
namespace {

constexpr int32_t kQuarterTurn = 16383;               // binary angle, one less than a quarter turn
constexpr float kMinSquaredLength = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

// |angle| of a signed 16-bit angle difference, as the 16-bit value the original compares.
int32_t angle_magnitude(int32_t angle) { return static_cast<uint16_t>(angle < 0 ? -angle : angle); }

}  // namespace

// math_segments_cross @0C109C4A: 1 when the segment a-b crosses the segment c-d. The two cross products
// (a - c) x (b - a) and (c - a) x (d - c) must have opposite signs, and either c lies ahead of a along a-b or a
// lies ahead of c along c-d. The original builds the difference vectors in its frame (with a third component of
// -1 that it never reads).
uint32_t segments_cross(float ax, float az, float bx, float bz, float cx, float cz, float dx, float dz) {
    const float acX = ax - cx, acZ = az - cz;  // a - c
    const float abX = bx - ax, abZ = bz - az;  // b - a
    const float caX = cx - ax, caZ = cz - az;  // c - a
    const float cdX = dx - cx, cdZ = dz - cz;  // d - c
    const float crossA = acX * abZ - acZ * abX;
    const float crossC = caX * cdZ - caZ * cdX;
    if (!(0.0f > crossA * crossC)) return 0;
    if (abX * caX + caZ * abZ > 0.0f) return 1;
    if (cdX * acX + acZ * cdZ > 0.0f) return 1;
    return 0;
}

// math_point_in_view_band @0C1099AA: 1 when the target point lies in the viewer's band. The viewer at (viewerX,
// viewerZ) faces `heading`; the target's direction relative to it and its distance decide:
// * far < 0 (looking backwards): behind (|relative| >= 16383), distance at most -near and at least -far;
// * near >= 0: in front (|relative| <= 16383) at a distance in [near, far];
// * near < 0: in front within far, or behind within -near;
// and in every case the sideways offset sin(relative) * distance must not exceed `side` (only that side is limited).
uint32_t point_in_view_band(uint32_t heading, ContextPointer context, float targetX, float targetZ, float viewerX,
                            float viewerZ, float near, float far, float side) {
    // The original computes the direction of (dx, dz, -1) through a vector helper inlined here: the third component
    // is a constant -1, so its "planar vector" tests (0 > -1) always hold and are left out. It also adds -0.0 to both
    // components before the direction call, which leaves these differences unchanged.
    GuestFrame frame(48);   // three floats, pr and 32 bytes of locals
    const float dx = targetX - viewerX, dz = targetZ - viewerZ;
    const uint32_t direction = static_cast<uint16_t>(context_angle(context, dx, dz));
    const int32_t relative = static_cast<int16_t>(direction - heading);
    const float distance = kMinSquaredLength > dx * dx + dz * dz ? 0.0f : std::sqrt(dx * dx + dz * dz);
    const int32_t magnitude = angle_magnitude(relative);

    if (0.0f > far) {
        if (magnitude < kQuarterTurn) return 0;
        if (distance > -near) return 0;
        if (-far > distance) return 0;
    } else if (!(0.0f > near)) {
        if (magnitude > kQuarterTurn) return 0;
        if (near > distance) return 0;
        if (distance > far) return 0;
    } else if (magnitude > kQuarterTurn) {
        if (distance > -near) return 0;
    } else {
        if (distance > far) return 0;
    }
    return fsca_sin_cos(static_cast<uint16_t>(relative)).sin * distance > side ? 0 : 1;
}

// math_point_in_front_band @0C109F36: the same test for points kept in memory (x at +0, z at +4), front sector
// only: 1 when `target` is ahead of `viewer` (|relative| < 16383), farther than `near`, not farther than `far`, and
// sin(relative) * distance does not exceed `side`. The inlined vector helper's "is it planar" tests compare the
// constant -1 it has just stored; the branches they never take would read a frame word nothing writes, and are left
// out. The original keeps `side` and `heading` in its frame.
uint32_t point_in_front_band(uint32_t target, uint32_t viewer, uint32_t heading, ContextPointer context, float near,
                             float far, float side) {
    GuestFrame frame(48);   // fr15, pr and 40 bytes of locals
    store<uint32_t>(frame[4], heading);
    store<float>(frame[0], side);
    const float dx = load<float>(target) - load<float>(viewer);
    const float dz = load<float>(target + 4) - load<float>(viewer + 4);
    const float distance = kMinSquaredLength > dx * dx + dz * dz ? 0.0f : std::sqrt(dx * dx + dz * dz);
    if (!(distance > near)) return 0;
    if (distance > far) return 0;
    const uint32_t direction = static_cast<uint16_t>(context_angle(context, dx, dz));
    const int32_t relative = static_cast<int16_t>(direction - load<uint32_t>(frame[4]));
    if (angle_magnitude(relative) >= kQuarterTurn) return 0;
    return fsca_sin_cos(static_cast<uint16_t>(relative)).sin * distance > load<float>(frame[0]) ? 0 : 1;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C109F36, math_point_in_front_band, game::math::point_in_front_band)
VS2_GAME_FUNCTION(0x0C109C4A, math_segments_cross, game::math::segments_cross)
VS2_GAME_FUNCTION(0x0C1099AA, math_point_in_view_band, game::math::point_in_view_band)
