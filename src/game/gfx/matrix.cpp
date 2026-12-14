// The graphics library's current matrix and matrix stack (see matrix.h).
#include "gfx/matrix.h"

#include <cstring>
#include <utility>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "math/vector.h"

namespace vs2::game::gfx {
namespace {

using math::load_float;
using math::store_float;
using vector_unit::require_single_moves;
using vector_unit::transform;
using vector_unit::Vec4;

float* current() { return g_cpu.xf.f; }    // XMTRX: the back FPU bank

// a . b over four components, exactly as fipr computes it.
float dot4(float a0, float a1, float a2, float a3, float b0, float b1, float b2, float b3) {
    return a0 * b0 + a1 * b1 + a2 * b2 + a3 * b3;
}

// The 64 bytes at `address` as one block of main RAM, or null when they are elsewhere (word by word then).
uint8_t* ram_block64(uint32_t address) {
    return is_ram(address) && (address & 0xFFFFFF) <= 0x1000000 - 64 ? g_ram + (address & 0xFFFFFF) : nullptr;
}

void load_matrix(float* m, uint32_t address) {
    if (uint8_t* p = ram_block64(address)) {   // bit copies either way
        std::memcpy(m, p, 64);
        return;
    }
    for (int i = 0; i < 16; ++i) m[i] = load_float(address + 4 * i);
}

}  // namespace

int32_t push_matrix(uint32_t matrix) {
    require_single_moves("gfx push_matrix entered with FPSCR.SZ=1");
    const uint32_t stack = MatrixStack::kAddress;
    const uint32_t top = R32(stack + MatrixStack::kTop);
    const int32_t depth = static_cast<int16_t>(R16(stack + MatrixStack::kDepth));
    const int32_t capacity = static_cast<int16_t>(R16(stack + MatrixStack::kCapacity));

    if (uint8_t* p = ram_block64(top))
        std::memcpy(p, current(), 64);
    else
        for (int i = 0; i < 16; ++i) store_float(top + 4 * i, current()[i]);
    W32(stack + MatrixStack::kTop, top + 64);
    W16(stack + MatrixStack::kDepth, static_cast<uint16_t>(depth + 1));
    if (matrix) load_matrix(current(), matrix);
    return capacity > depth;
}

int32_t pop_matrix(int32_t count) {
    require_single_moves("gfx pop_matrix entered with FPSCR.SZ=1");
    if (count <= 0) count = 1;
    const uint32_t stack = MatrixStack::kAddress;
    const int32_t depth = static_cast<int16_t>(R16(stack + MatrixStack::kDepth));
    const int32_t capacity = static_cast<int16_t>(R16(stack + MatrixStack::kCapacity));
    const bool deepEnough = depth >= count;
    const int32_t newDepth = deepEnough ? depth - count : 0;

    const uint32_t entry = R32(stack + MatrixStack::kBase) + static_cast<uint32_t>(newDepth) * 64;
    W16(stack + MatrixStack::kDepth, static_cast<uint16_t>(newDepth));
    if (newDepth < capacity) W32(stack + MatrixStack::kTop, entry);
    load_matrix(current(), entry);
    return deepEnough;
}

void multiply_matrix(uint32_t matrix) {
    require_single_moves("gfx multiply_matrix entered with FPSCR.SZ=1");
    float lhs[16];
    load_matrix(lhs, matrix);
    float* m = current();
    for (int column = 0; column < 4; ++column) {
        float* c = m + 4 * column;
        const Vec4 r = transform(lhs, {c[0], c[1], c[2], c[3]});
        c[0] = r.x, c[1] = r.y, c[2] = r.z, c[3] = r.w;
    }
}

void transpose_matrix() {
    require_single_moves("gfx transpose_matrix entered with FPSCR.SZ=1");
    float* m = current();
    for (int row = 0; row < 4; ++row)
        for (int column = row + 1; column < 4; ++column) std::swap(m[row + 4 * column], m[column + 4 * row]);
}

void invert_rigid_matrix() {
    require_single_moves("gfx invert_rigid_matrix entered with FPSCR.SZ=1");
    float* m = current();
    const float tx = m[12], ty = m[13], tz = m[14];
    // Projections of the translation on the rotation's columns. The original
    // computes the third one with the old m[11] after zeroing it as
    // m[11] - m[11] (which keeps a NaN), and the zero row entries the same way.
    const float bottom2 = m[11] - m[11];
    const float d0 = dot4(tx, ty, tz, 1.0f, m[0], m[1], m[2], 0.0f);
    const float d1 = dot4(tx, ty, tz, 1.0f, m[4], m[5], m[6], 0.0f);
    const float d2 = dot4(tx, ty, tz, 1.0f, m[8], m[9], m[10], bottom2);

    std::swap(m[1], m[4]);
    std::swap(m[2], m[8]);
    std::swap(m[6], m[9]);
    m[3] = d0 - d0;
    m[7] = d1 - d1;
    m[11] = d2 - d2;
    m[12] = 0.0f - d0;
    m[13] = 0.0f - d1;
    m[14] = (tz - tz) - d2;
    m[15] = 1.0f;
}

void translate_matrix(float x, float y, float z) {
    require_single_moves("gfx translate_matrix entered with FPSCR.SZ=1");
    float* m = current();
    const Vec4 t = transform(m, {x, y, z, 1.0f});
    m[12] = t.x, m[13] = t.y, m[14] = t.z, m[15] = t.w;
}

void translate_matrix_by(uint32_t vec3) {
    translate_matrix(load_float(vec3), load_float(vec3 + 4), load_float(vec3 + 8));
}

void transform_direction(uint32_t v, uint32_t out) {
    require_single_moves("gfx transform_direction entered with FPSCR.SZ=1");
    const Vec4 r = transform(current(), {load_float(v), load_float(v + 4), load_float(v + 8), 0.0f});
    store_float(out + 8, r.z);
    store_float(out + 4, r.y);
    store_float(out + 0, r.x);
}

void transform_point(uint32_t v, uint32_t out) {
    require_single_moves("gfx transform_point entered with FPSCR.SZ=1");
    const Vec4 r = transform(current(), {load_float(v), load_float(v + 4), load_float(v + 8), 1.0f});
    store_float(out + 12, r.w);
    store_float(out + 8, r.z);
    store_float(out + 4, r.y);
    store_float(out + 0, r.x);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0297D0, gfx_mtx_push, game::gfx::push_matrix)
VS2_GAME_FUNCTION(0x0C029780, gfx_mtx_pop, game::gfx::pop_matrix)
VS2_GAME_FUNCTION(0x0C0294A0, gfx_mtx_multiply, game::gfx::multiply_matrix)
VS2_GAME_FUNCTION(0x0C029F00, gfx_mtx_transpose, game::gfx::transpose_matrix)
VS2_GAME_FUNCTION(0x0C029890, gfx_mtx_invert_rigid, game::gfx::invert_rigid_matrix)
VS2_GAME_FUNCTION(0x0C029F30, gfx_mtx_translate_xyz, game::gfx::translate_matrix)
VS2_GAME_FUNCTION(0x0C029F60, gfx_mtx_translate, game::gfx::translate_matrix_by)
VS2_GAME_FUNCTION(0x0C028790, gfx_mtx_transform_dir, game::gfx::transform_direction)
VS2_GAME_FUNCTION(0x0C0286F0, gfx_mtx_transform_point, game::gfx::transform_point)
