// Small vector helpers on the game's float vectors in guest memory.
//
// A Vec3 lives in guest memory as three consecutive floats (x, y, z); the
// functions take its 32-bit SH-4 address. Results are bit-identical to the
// original code (same operations, same order).
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::math {

struct Vec3 {
    float x, y, z;
};

inline float load_float(uint32_t address) { return load<float>(address); }
inline void store_float(uint32_t address, float f) { store<float>(address, f); }
inline Vec3 load_vec3(uint32_t address) {
    return {load_float(address), load_float(address + 4), load_float(address + 8)};
}

// 1 / sqrt(x); FLT_MAX for 0.
float inverse_sqrt(float x);
// Length of the vector at `v`.
float length(uint32_t v);
// out = v scaled to `newLength`; returns the length v had.
float scale_to_length(uint32_t out, uint32_t v, float newLength);

}  // namespace vs2::game::math
