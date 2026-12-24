// The graphics library's current matrix (XMTRX, the back floating-point bank) as the game's math code uses it with
// the SH-4 vector instruction `ftrv`. Column-major: element (row r, column c) is m[r + 4 c].
#pragma once
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "math/fsca.h"

namespace vs2::game::math {

// The vector-unit helpers are shared with the graphics code (gfx/vector_unit.h).
using gfx::vector_unit::require_single_moves;
using gfx::vector_unit::transform;
using gfx::vector_unit::Vec4;

inline float* current_matrix() { return g_cpu.xf.f; }

// Column `index` of the matrix `m` (column-major) set to v.
inline void store_column(float* m, int index, Vec4 v) {
    m[4 * index] = v.x, m[4 * index + 1] = v.y, m[4 * index + 2] = v.z, m[4 * index + 3] = v.w;
}

// The game's inline rotations of the current matrix by a binary angle: fsca's sine and cosine, then the two changed
// columns as products with the old matrix (gfx::vector_unit::rotate_*). FPUL is left holding the angle, as the
// original's `lds` leaves it.
inline void rotate_current_z(uint32_t angle) {
    g_cpu.fpul = angle;
    const SineCosine a = fsca_sin_cos(angle);
    gfx::vector_unit::rotate_z(a.sin, a.cos);
}
inline void rotate_current_y(uint32_t angle) {
    g_cpu.fpul = angle;
    const SineCosine a = fsca_sin_cos(angle);
    gfx::vector_unit::rotate_y(a.sin, a.cos);
}
inline void rotate_current_x(uint32_t angle) {
    g_cpu.fpul = angle;
    const SineCosine a = fsca_sin_cos(angle);
    gfx::vector_unit::rotate_x(a.sin, a.cos);
}
// current = current * Translate(x, 0, 0) (the translation column only).
inline void translate_current_x(float x) { gfx::vector_unit::translate(x, 0.0f, 0.0f); }

// current = matrix * current (math_mtx_multiply_paired).
void multiply_current_paired(uint32_t matrix);
// current = current * matrix, leaving the banks switched (math_mtx_postmultiply).
void multiply_current_by(uint32_t matrix);
void multiply_current_by_values(const float* matrix);
// Turns the current matrix toward a world point; stores the point's distance (mtx_aim_at_point).
void aim_at_point(uint32_t point, float& outDistance);

}  // namespace vs2::game::math
