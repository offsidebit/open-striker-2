// The SH-4 FPU's matrix bank and vector instructions, as the graphics code uses them.
//
// The graphics library keeps its current matrix in the back floating-point bank (XMTRX), column-major: element
// (row r, column c) is xf[r + 4 * c], so column c is xf[4c .. 4c+3]. The hand-written routines move whole
// registers around - single moves with FPSCR.SZ = 0, 64-bit pair moves after `fschg`, bank swaps with `frchg` -
// and these helpers do the same moves as bit copies and the same products in the same summation order as the
// emulated `ftrv` / `fipr` (src/cpu/sh4ctx.h), so the results are bit-identical.
//
// Every routine using them is entered with FPSCR.SZ = 0 (FPU-mode audit); they check it, because with SZ = 1 the
// originals' single moves would be pair moves and do something else.
#pragma once
#include <cstdint>

#include "guest.h"
#include "rc_runtime.h"

namespace vs2::game::gfx::vector_unit {

constexpr int kMatrixWords = 16;

inline void require_single_moves(const char* what) {
    if (g_cpu.fpscr & FPSCR_SZ) sh4_fatal(what, g_cpu.pr);
}

inline float* xmtrx() { return g_cpu.xf.f; }

struct Vec4 {
    float x, y, z, w;
};

// m * v exactly as `ftrv` computes it: every term, zeros included (a zero times an infinity is a NaN), summed in
// this order.
inline Vec4 transform(const float* m, Vec4 v) {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] * v.w,
            m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13] * v.w,
            m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w,
            m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w};
}

// XMTRX * v.
inline Vec4 transform(Vec4 v) { return transform(g_cpu.xf.f, v); }

// a . b over four components, exactly as `fipr` computes it.
inline float dot(Vec4 a, Vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

// The squared length of the planar vector (dx, dz) as the game computes it: (dx, dz, 0, 0) in fv4 and
// `fipr fv4,fv4`. fr4..fr7 are left as the original leaves them; the result is fr7.
inline float planar_length_squared(float dx, float dz) {
    g_cpu.fr.f[4] = dx;
    g_cpu.fr.f[5] = dz;
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

// Column c of XMTRX.
inline Vec4 column(int c) {
    const float* m = g_cpu.xf.f + 4 * c;
    return {m[0], m[1], m[2], m[3]};
}
inline void set_column(int c, Vec4 v) {
    float* m = g_cpu.xf.f + 4 * c;
    m[0] = v.x, m[1] = v.y, m[2] = v.z, m[3] = v.w;
}

// XMTRX = XMTRX * rotation, for a rotation given by its sine and cosine. The library computes the two changed
// columns with two `ftrv` on the rotation's columns (zeros from `fldi0`, the minus sign from `fneg`), both from the
// old matrix, and writes them back with pair moves.
inline void rotate_x(float s, float c) {   // columns 1 and 2: (0, c, s, 0) and (0, -s, c, 0)
    const Vec4 c1 = transform({0.0f, c, s, 0.0f});
    const Vec4 c2 = transform({0.0f, -s, c, 0.0f});
    set_column(1, c1);
    set_column(2, c2);
}
inline void rotate_y(float s, float c) {   // columns 0 and 2: (c, 0, -s, 0) and (s, 0, c, 0)
    const Vec4 c0 = transform({c, 0.0f, -s, 0.0f});
    const Vec4 c2 = transform({s, 0.0f, c, 0.0f});
    set_column(0, c0);
    set_column(2, c2);
}
inline void rotate_z(float s, float c) {   // columns 0 and 1: (c, s, 0, 0) and (-s, c, 0, 0)
    const Vec4 c0 = transform({c, s, 0.0f, 0.0f});
    const Vec4 c1 = transform({-s, c, 0.0f, 0.0f});
    set_column(0, c0);
    set_column(1, c1);
}

// XMTRX = XMTRX * Translate(x, y, z): the translation column becomes XMTRX * (x, y, z, 1).
inline void translate(float x, float y, float z) { set_column(3, transform({x, y, z, 1.0f})); }

// XMTRX = XMTRX * Scale(sx, sy, sz): columns 0..2 multiplied by the factors (the library's frchg + fmul sequence,
// element * factor). The fourth column is kept.
inline void scale_columns(float sx, float sy, float sz) {
    float* m = g_cpu.xf.f;
    for (int i = 0; i < 4; ++i) m[i] = m[i] * sx;
    for (int i = 4; i < 8; ++i) m[i] = m[i] * sy;
    for (int i = 8; i < 12; ++i) m[i] = m[i] * sz;
}

// XMTRX = identity. The library builds it with `fldi0`/`fldi1` and pair moves; the result is +0.0 and 1.0.
inline void load_identity() {
    float* m = g_cpu.xf.f;
    for (int i = 0; i < kMatrixWords; ++i) m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

// The 16 words at `address` into XMTRX, and back (register moves: the bits are copied unchanged).
inline void load_matrix(uint32_t address) {
    for (int i = 0; i < kMatrixWords; ++i) g_cpu.xf.u[i] = load<uint32_t>(address + 4 * i);
}
inline void store_matrix(uint32_t address) {
    for (int i = 0; i < kMatrixWords; ++i) store<uint32_t>(address + 4 * i, g_cpu.xf.u[i]);
}

}  // namespace vs2::game::gfx::vector_unit
