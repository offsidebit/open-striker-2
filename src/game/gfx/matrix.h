// The graphics library's current matrix and matrix stack.
//
// The current matrix lives where the SH-4 keeps it for its vector
// instruction: the back floating-point bank (XMTRX), as a column-major 4x4
// matrix - element (row r, column c) is m[r + 4 * c]. ftrv computes M * v;
// the transforms here use the same products and the same summation order,
// so results are bit-identical to the original assembly routines.
//
// These routines are always entered with FPSCR.SZ = 0 (FPU-mode audit,
// docs/07); they check it, because with SZ = 1 the originals would move
// register pairs and do something else.
#pragma once
#include <cstdint>

#include "gfx/functions.h"

namespace vs2::game::gfx {

// The matrix stack: depth and capacity, and 64-byte entries from `base`;
// `top` is where the next push stores.
struct MatrixStack {
    static constexpr uint32_t kAddress = 0x0C1AD308;
    static constexpr uint32_t kDepth = 0, kCapacity = 2, kBase = 4, kTop = 8;
};

// Saves the current matrix on the stack and, if `matrix` is not null, makes
// the 16 floats there current. Returns whether the stack was below capacity.
int32_t push_matrix(uint32_t matrix);
// Restores the matrix `count` levels down (at least 1; clamped at the
// bottom). Returns whether the stack was that deep.
int32_t pop_matrix(int32_t count);

// current = matrix * current, for the 16 floats at `matrix`.
void multiply_matrix(uint32_t matrix);
void transpose_matrix();
// Inverse of a rigid transform (rotation + translation): transposes the
// rotation and replaces the translation t by -(R^T t).
void invert_rigid_matrix();
// current = current * Translate(x, y, z).
void translate_matrix(float x, float y, float z);
void translate_matrix_by(uint32_t vec3);

// out(xyz) = current * (v, 0): a direction (no translation).
void transform_direction(uint32_t v, uint32_t out);
// out(xyzw) = current * (v, 1): a point.
void transform_point(uint32_t v, LinePoint& out);

}  // namespace vs2::game::gfx
