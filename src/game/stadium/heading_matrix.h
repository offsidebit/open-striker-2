// The stadium drawers' inline "matrix = rotation about y": the current matrix (XMTRX) is replaced by the rotation
// alone, built with pair moves from fsca's sine and cosine, zeros from `fldi0` and -sin from `fneg`.
#pragma once
#include <cstdint>

#include "abi.h"
#include "math/current_matrix.h"
#include "math/fsca.h"

namespace vs2::game::stadium {

// XMTRX = the rotation about y by the binary angle `angle`; FPUL keeps the angle, as the original's `lds` leaves it.
inline void set_rotation_y(uint32_t angle) {
    g_cpu.fpul = angle;
    const math::SineCosine a = math::fsca_sin_cos(angle);
    float* m = math::current_matrix();
    m[0] = a.cos, m[1] = 0.0f, m[2] = -a.sin, m[3] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f, m[7] = 0.0f;
    m[8] = a.sin, m[9] = 0.0f, m[10] = a.cos, m[11] = 0.0f;
    m[12] = 0.0f, m[13] = 0.0f, m[14] = 0.0f, m[15] = 1.0f;
}

}  // namespace vs2::game::stadium
