// The two points on either side of a triangle's first vertex, at a given distance along the triangle's unit normal
// (used by the goal-net geometry set-up).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// gfx_triangle_normal_offsets: triangle (p0, p1, p2) - p0 = (x0, y0, z0), p1 = (x1, y1, z1), p2 = (x2, y2, z2) with z2 the first
// stack argument. The normal is (p1 - p0) x (p2 - p0); p0 plus the normal scaled to `distance` (second stack
// argument) is written to (*plusX, *plusY, *plusZ), p0 minus it to (*minusX, *minusY, *minusZ) (the last two
// pointers are the third and fourth stack arguments). A normal whose squared length is below 0.001 gives p0 for
// both points; below 1e-7 the reciprocal length would be taken as 0 (unreachable after the first test, kept as in
// the original).
void triangle_normal_offsets(uint32_t plusX, uint32_t plusY, uint32_t plusZ, uint32_t minusX, float x0, float y0,
                             float z0, float x1, float y1, float z1, float x2, float y2) {
    constexpr float kDegenerate = 0x1.0624dcp-10f;   // 0.001 as the game stores it (0x3A83126E)
    constexpr float kTiny = 0x1.ad7f28p-24f;         // 1e-7 as the game stores it (0x33D6BF94)
    const float z2 = stack_argument<float>(0);
    const float distance = stack_argument<float>(1);
    const uint32_t minusY = stack_argument(2), minusZ = stack_argument(3);

    const float e1x = x1 - x0, e1y = y1 - y0, e1z = z1 - z0;
    const float e2x = x2 - x0, e2y = y2 - y0, e2z = z2 - z0;
    const float nx = e1y * e2z - e1z * e2y;
    const float ny = e1z * e2x - e1x * e2z;
    const float nz = e1x * e2y - e2x * e1y;
    const float lengthSquared = nz * nz + (nx * nx + ny * ny);
    if (kDegenerate > lengthSquared) {
        store<float>(minusX, x0);
        store<float>(plusX, x0);
        store<float>(minusZ, z0);
        store<float>(plusZ, z0);
        store<float>(minusY, y0);
        store<float>(plusY, y0);
        return;
    }
    const float inverseLength = kTiny > lengthSquared ? 0.0f : 1.0f / std::sqrt(lengthSquared);
    const float scale = distance * inverseLength;
    const float ox = nx * scale, oy = ny * scale, oz = nz * scale;
    store<float>(plusX, ox + x0);
    store<float>(plusY, oy + y0);
    store<float>(plusZ, oz + z0);
    store<float>(minusX, x0 - ox);
    store<float>(minusY, y0 - oy);
    store<float>(minusZ, z0 - oz);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CC000, gfx_triangle_normal_offsets, game::gfx::triangle_normal_offsets)
