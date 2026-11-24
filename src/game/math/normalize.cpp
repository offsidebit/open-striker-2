// Normalizing a vector in place with the SH-4's vector dot product and reciprocal square root.
#include <cmath>

#include "abi.h"
#include "math/vector.h"

namespace vs2::game::math {

// vec3_normalize_in_place: v *= 1 / sqrt(v . v), the dot product taken over four components with w = 0 (fipr) and
// the reciprocal square root as fsrra gives it. There is no guard: a zero vector becomes infinities or NaNs.
void normalize_in_place(uint32_t v) {
    const float x = load_float(v), y = load_float(v + 4), z = load_float(v + 8), w = 0.0f;
    const float inverseLength = 1.0f / std::sqrt(x * x + y * y + z * z + w * w);
    const float nx = x * inverseLength, ny = y * inverseLength, nz = z * inverseLength;
    store_float(v + 8, nz);
    store_float(v + 4, ny);
    store_float(v, nx);
    // The original is a register-level leaf: it leaves the result in fr4..fr6 and the factor in fr7.
    g_cpu.fr.f[4] = nx, g_cpu.fr.f[5] = ny, g_cpu.fr.f[6] = nz, g_cpu.fr.f[7] = inverseLength;
}

// vec3_normalize_in_place_return_length @0C02A310: the same normalization as the routine above - fipr, then
// fsrra for the factor - on the vector at `v`, and the length (fsqrt of the dot product) comes back in fr0. The
// vector's address is parked in the word below the stack pointer, as the original does; fr3 is untouched and fr4..fr7
// hold the result and the factor.
float normalize_return_length(uint32_t v) {
    GuestFrame frame(4);
    store<uint32_t>(frame[0], v);
    Sh4Ctx& cpu = g_cpu;
    cpu.fr.f[4] = load_float(v);
    cpu.fr.f[5] = load_float(v + 4);
    cpu.fr.f[6] = load_float(v + 8);
    cpu.fr.u[7] = 0;
    op_fipr(&cpu, 1, 1);
    cpu.fr.u[0] = cpu.fr.u[7];
    cpu.fr.f[0] = std::sqrt(cpu.fr.f[0]);
    cpu.fr.f[7] = 1.0f / std::sqrt(cpu.fr.f[7]);
    cpu.fr.f[6] *= cpu.fr.f[7];
    cpu.fr.f[5] *= cpu.fr.f[7];
    cpu.fr.f[4] *= cpu.fr.f[7];
    store_float(v + 8, cpu.fr.f[6]);
    store_float(v + 4, cpu.fr.f[5]);
    store_float(v, cpu.fr.f[4]);
    return cpu.fr.f[0];
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C02A390, vec3_normalize_in_place, game::math::normalize_in_place)
VS2_GAME_FUNCTION(0x0C02A310, vec3_normalize_in_place_return_length, game::math::normalize_return_length)
