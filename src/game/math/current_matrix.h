// The graphics library's current matrix (XMTRX, the back floating-point bank) as the game's math code uses it with
// the SH-4 vector instruction `ftrv`. Column-major: element (row r, column c) is m[r + 4 c].
#pragma once
#include <cstdint>

#include "abi.h"

namespace vs2::game::math {

struct Vec4 {
    float x, y, z, w;
};

inline float* current_matrix() { return g_cpu.xf.f; }

// m * v exactly as ftrv computes it: every term, zeros included (a zero times an infinity is a NaN), summed in
// this order.
inline Vec4 transform(const float* m, Vec4 v) {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] * v.w,
            m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13] * v.w,
            m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w,
            m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w};
}

inline void store_column(float* m, int index, Vec4 v) {
    m[4 * index] = v.x, m[4 * index + 1] = v.y, m[4 * index + 2] = v.z, m[4 * index + 3] = v.w;
}

// Stops the game when a routine that moves single floats is entered with FPSCR.SZ = 1 (it would move pairs).
inline void require_single_moves(const char* what) {
    if (g_cpu.fpscr & FPSCR_SZ) sh4_fatal(what, g_cpu.pr);
}

// current = matrix * current (math_mtx_multiply_paired).
void multiply_current_paired(uint32_t matrix);
// current = current * matrix, leaving the banks switched (math_mtx_postmultiply).
void multiply_current_by(uint32_t matrix);
// Turns the current matrix toward a world point; stores the point's distance (mtx_aim_at_point).
void aim_at_point(uint32_t point, uint32_t outDistance);

}  // namespace vs2::game::math
