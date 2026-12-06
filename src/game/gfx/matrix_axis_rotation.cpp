// More graphics-library routines on the current matrix (XMTRX): dropping matrix-stack levels without reloading,
// the rotation about an arbitrary axis, the "second form" rotations about X, Y and Z (the sine's sign the other way
// round, or the result stored in the other columns), and the camera basis pushed and multiplied by the view matrix.
//
// The sincos rotations are hand-written: two `ftrv` on the rotation's changed columns (zeros from `fldi0`, the minus
// sign from `fneg`), both from the old matrix, then pair moves (`fschg`) into XMTRX. Like the other rotations
// (matrix_bank.cpp) the versions here do the same products on XMTRX and leave FPSCR as they found it; what the
// originals leave in the front bank's scratch registers is not kept.
#include <cstdint>

#include "abi.h"
#include "gfx/matrix.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/current_matrix.h"
#include "math/trig.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::set_column;
using vector_unit::transform;
using vector_unit::Vec4;

constexpr uint32_t kMatrixBytes = 64;
constexpr uint32_t kCameraBasisMatrix = 0x0C1AD5D0;   // pushed by gfx_mtx_push_camera_basis_postmultiply_view
constexpr uint32_t kCameraMatrixStack = 0x0C1AD320;   // +8: the view matrix multiplied on
constexpr uint32_t kDrawLinesDefault = 0x0C0294E0;    // gfx_draw_lines_default
constexpr uint32_t kOneBits = 0x3F800000;

}  // namespace

// 0C029720: drops `count` levels of the matrix stack (at least 1; clamped at the bottom) without loading the matrix
// there: the depth is lowered and, when the new depth is below the capacity, the top pointer moved to its entry.
// Returns whether the stack was that deep. (gfx_mtx_pop is the same with the matrix reloaded.)
int32_t gfx_mtx_stack_pop_count_clamped(int32_t count) {
    if (!(count > 0)) count = 1;
    const uint32_t stack = MatrixStack::kAddress;
    const int32_t depth = static_cast<int16_t>(R16(stack + MatrixStack::kDepth));
    const int32_t capacity = static_cast<int16_t>(R16(stack + MatrixStack::kCapacity));
    const bool deepEnough = depth >= count;
    const int32_t newDepth = deepEnough ? depth - count : 0;
    const uint32_t entry =
        R32(stack + MatrixStack::kBase) + ((static_cast<uint32_t>(newDepth) << 8) >> 2);   // shll8, shlr2
    W16(stack + MatrixStack::kDepth, static_cast<uint16_t>(newDepth));
    if (!(newDepth >= capacity)) W32(stack + MatrixStack::kTop, entry);
    return deepEnough;
}

// 0C029A20: current = current * R, R the rotation by the angle with sine `s` and cosine `c` about the unit axis at
// `axis`, built in a 64-byte frame on the game's stack (below the saved fr15, fr13 and pr) and multiplied on with
// math_mtx_postmultiply. With t = 1 - c, columns (x, y, z, 0):
//   (c(1-xx)+xx, sz+txy, txz-sy), (txy-sz, c(1-yy)+yy, sx+tyz), (sy+txz, tyz-sx, c(1-zz)+zz), translation 0, w 1.
// The fmac terms are c * (1 - aa) + aa; the products are formed as the original pairs them ((t x) y, (t y) z, (t x) z).
void gfx_mtx_rotate_about_axis_sincos(uint32_t axis, float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_about_axis_sincos entered with FPSCR.SZ=1");
    const float x = load<float>(axis), y = load<float>(axis + 4), z = load<float>(axis + 8);
    const float t = 1.0f - c;
    const float sx = s * x, sy = s * y, sz = s * z;
    const float tx = t * x, ty = t * y;
    const float txy = tx * y, tyz = ty * z, txz = tx * z;
    const float xx = x * x, yy = y * y, zz = z * z;

    const PushedWords saved({g_cpu.fr.u[15], g_cpu.fr.u[13], g_cpu.pr});
    const GuestFrame frame(kMatrixBytes);
    const auto put = [&](uint32_t offset, float value) { store<float>(frame[offset], value); };
    put(0, c * (1.0f - xx) + xx);
    put(4, sz + txy);
    put(8, txz - sy);
    put(16, txy - sz);
    put(20, c * (1.0f - yy) + yy);
    put(24, sx + tyz);
    put(32, sy + txz);
    put(36, tyz - sx);
    put(40, c * (1.0f - zz) + zz);
    for (const uint32_t offset : {56u, 52u, 48u, 44u, 28u, 12u}) put(offset, 0.0f);
    store<uint32_t>(frame[60], kOneBits);
    // fr13 and fr15 are popped after the call (into the bank math_mtx_postmultiply leaves in front); this version
    // never changes them, and the callee puts the values it found back.
    math::multiply_current_by(frame[0]);
}

// 0C029A00: the same rotation by the binary angle `angle` (math_cos_u16, math_sin_u16), entered with the axis in r4
// and the angle in r5; runs into 0C029A20.
void gfx_mtx_rotate_about_axis_u16(uint32_t axis, uint32_t angle) {
    float s, c;
    {
        const PushedWords saved({g_cpu.pr, axis, angle});
        c = math::cos(static_cast<math::BinaryAngle>(angle));
        const PushedWords cosine({float_bits(c)});   // fmov.s fr0,@-r15
        s = math::sin(static_cast<math::BinaryAngle>(angle));
    }
    gfx_mtx_rotate_about_axis_sincos(axis, s, c);
}

// 0C029B20: columns 1 and 2 = XMTRX * (0, c, s, 0) and XMTRX * (0, s, c, 0).
void gfx_mtx_rotate_x_sincos_second_form(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_x_sincos_second_form entered with FPSCR.SZ=1");
    const Vec4 c1 = transform({0.0f, c, s, 0.0f});
    const Vec4 c2 = transform({0.0f, s, c, 0.0f});
    set_column(1, c1);
    set_column(2, c2);
}

// 0C029BE0: columns 0 and 2 = XMTRX * (c, 0, s, 0) and XMTRX * (-s, 0, c, 0).
void gfx_mtx_rotate_y_sincos_second_form(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_y_sincos_second_form entered with FPSCR.SZ=1");
    const Vec4 c0 = transform({c, 0.0f, s, 0.0f});
    const Vec4 c2 = transform({-s, 0.0f, c, 0.0f});
    set_column(0, c0);
    set_column(2, c2);
}

// 0C029C40: columns 0 and 1 = XMTRX * (c, s, 0, 0) and XMTRX * (-s, c, 0, 0).
void gfx_mtx_rotate_z_sincos(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_z_sincos entered with FPSCR.SZ=1");
    vector_unit::rotate_z(s, c);
}

// 0C029CA0: columns 0 and 1 = XMTRX * (c, -s, 0, 0) and XMTRX * (s, c, 0, 0).
void gfx_mtx_rotate_z_sincos_second_form(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_z_sincos_second_form entered with FPSCR.SZ=1");
    const Vec4 c0 = transform({c, -s, 0.0f, 0.0f});
    const Vec4 c1 = transform({s, c, 0.0f, 0.0f});
    set_column(0, c0);
    set_column(1, c1);
}

// 0C02BD20: pushes the camera basis matrix (making it current), multiplies the view matrix (the one at +8 of the
// camera matrix stack 0C1AD320) on, and tail-jumps to gfx_draw_lines_default.
void gfx_mtx_push_camera_basis_postmultiply_view() {
    {
        const PushedWords saved({g_cpu.pr});
        push_matrix(kCameraBasisMatrix);
        math::multiply_current_by(load<uint32_t>(kCameraMatrixStack + 8));
    }
    tail_call_game(kDrawLinesDefault);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C029720, gfx_mtx_stack_drop_levels, game::gfx::gfx_mtx_stack_pop_count_clamped)
VS2_GAME_FUNCTION(0x0C029A00, gfx_mtx_rotate_about_axis_u16, game::gfx::gfx_mtx_rotate_about_axis_u16)
VS2_GAME_FUNCTION(0x0C029A20, gfx_mtx_rotate_about_axis_sincos, game::gfx::gfx_mtx_rotate_about_axis_sincos)
VS2_GAME_FUNCTION(0x0C029B20, gfx_mtx_rotate_x_sincos_second_form, game::gfx::gfx_mtx_rotate_x_sincos_second_form)
VS2_GAME_FUNCTION(0x0C029BE0, gfx_mtx_rotate_y_sincos_second_form, game::gfx::gfx_mtx_rotate_y_sincos_second_form)
VS2_GAME_FUNCTION(0x0C029C40, gfx_mtx_rotate_z_sincos, game::gfx::gfx_mtx_rotate_z_sincos)
VS2_GAME_FUNCTION(0x0C029CA0, gfx_mtx_rotate_z_sincos_second_form, game::gfx::gfx_mtx_rotate_z_sincos_second_form)
VS2_GAME_FUNCTION(0x0C02BD20, gfx_mtx_push_camera_basis_postmultiply_view,
                  game::gfx::gfx_mtx_push_camera_basis_postmultiply_view)
