// Inline current-matrix (XMTRX) steps the HUD drawers share. The originals write them out each time: the rotation
// part set through a bank swap, a translation by a `ftrv` product, and a column scaling whose three factors go
// through the stack around a bank swap.
#pragma once
#include <cstdint>

#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::hud::matrix_steps {

// The rotation part of the current matrix becomes the identity and its translation (x, y, z); the bottom row
// (elements 3, 7, 11, 15) keeps the current matrix's.
inline void place_at(float x, float y, float z) {
    float* m = math::current_matrix();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    m[12] = x, m[13] = y, m[14] = z;
}

// The same with the three floats at `position`.
inline void place_at(uint32_t position) {
    place_at(load<float>(position), load<float>(position + 4), load<float>(position + 8));
}

// current = current * Scale(sx, sy, sz). The original pushes the factors (z first) just below the stack pointer and
// pops them one at a time inside a bank swap, parking element 15 in FPUL meanwhile: the three words stay in the
// dead stack and FPUL keeps element 15, both mirrored here.
inline void scale_columns(float sx, float sy, float sz) {
    const uint32_t sp = g_cpu.r[15];
    store<float>(sp - 4, sz);
    store<float>(sp - 8, sy);
    store<float>(sp - 12, sx);
    g_cpu.fpul = g_cpu.xf.u[15];
    gfx::vector_unit::scale_columns(sx, sy, sz);
}

}  // namespace vs2::game::hud::matrix_steps
