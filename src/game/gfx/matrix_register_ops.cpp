// Hand-written graphics-library routines that work on the current matrix (XMTRX, the back floating-point bank)
// directly: rotations by a 16-bit binary angle, a per-column scale, a point transform, the normalising inverse of
// a rigid transform, loading the model matrix, and the screen matrix times a slot's matrix.
//
// The originals swap banks (`frchg`), move register pairs (`fschg`) and use `ftrv` / `fipr` / `fsrra`; the versions
// here do the same arithmetic in the same order on XMTRX (gfx/vector_unit.h) and leave FPSCR as they found it. FPUL
// is set where the original leaves something in it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::Vec4;

constexpr uint32_t kSignBit = 0x80000000;
constexpr uint32_t kModelMatrix = 0x0C361FBC;       // render state +128: the matrix models are drawn relative to
constexpr uint32_t kScreenMatrix = 0x0C1AD538;      // the buffer gfx_screen_matrix fills
constexpr uint32_t kSlotMatrixStack = 0x0C1AD32C;   // +8: the slot's matrix

}  // namespace

// gfx_mtx_rotate_{x,y,z}_u16_angle: current = current * rotation about the axis by the binary angle `angle` (low
// 16 bits; FPUL keeps the whole word).
void gfx_mtx_rotate_x_u16_angle(uint32_t angle) {
    vector_unit::require_single_moves("gfx_mtx_rotate_x_u16_angle entered with FPSCR.SZ=1");
    math::rotate_current_x(angle);
}
void gfx_mtx_rotate_y_u16_angle(uint32_t angle) {
    vector_unit::require_single_moves("gfx_mtx_rotate_y_u16_angle entered with FPSCR.SZ=1");
    math::rotate_current_y(angle);
}
void gfx_mtx_rotate_z_u16_angle(uint32_t angle) {
    vector_unit::require_single_moves("gfx_mtx_rotate_z_u16_angle entered with FPSCR.SZ=1");
    math::rotate_current_z(angle);
}

// gfx_mtx_scale_rows_by_vec3: XMTRX's columns 0, 1 and 2 multiplied by the three floats at `factors` (the original
// does it in the swapped bank, with fr15 parked in FPUL, which therefore ends up holding XMTRX element 15).
void gfx_mtx_scale_rows_by_vec3(uint32_t factors) {
    vector_unit::require_single_moves("gfx_mtx_scale_rows_by_vec3 entered with FPSCR.SZ=1");
    g_cpu.fpul = g_cpu.xf.u[15];
    vector_unit::scale_columns(load<float>(factors), load<float>(factors + 4), load<float>(factors + 8));
}

// gfx_mtx_transform_point_xyz: out.xyz = XMTRX * (point, 1), stored from the last component back.
void gfx_mtx_transform_point_xyz(uint32_t point, uint32_t out) {
    vector_unit::require_single_moves("gfx_mtx_transform_point_xyz entered with FPSCR.SZ=1");
    const Vec4 r = vector_unit::transform({load<float>(point), load<float>(point + 4), load<float>(point + 8), 1.0f});
    store<float>(out + 8, r.z);
    store<float>(out + 4, r.y);
    store<float>(out + 0, r.x);
}

// gfx_mtx_invert_rigid_from_registers: XMTRX becomes the inverse of a rotation + translation, with each rotation
// column normalised: the translation's projections on the three columns (fipr), the columns' squared lengths, their
// reciprocal square roots (fsrra), then the transposed and scaled rotation and the negated, scaled projections as the
// new translation. All of it in the swapped bank, so the front bank is untouched; FPUL ends with the last element
// moved through it. The zeroed elements are x - x (a NaN stays a NaN), as the original computes them.
void gfx_mtx_invert_rigid_from_registers() {
    vector_unit::require_single_moves("gfx_mtx_invert_rigid_from_registers entered with FPSCR.SZ=1");
    float* f = g_cpu.xf.f;
    uint32_t* u = g_cpu.xf.u;
    // fipr fv3,fvN: fr[4N+3] = fv3 . fvN, each with the old fr[4N+3].
    f[3] = f[12] * f[0] + f[13] * f[1] + f[14] * f[2] + f[15] * f[3];
    f[7] = f[12] * f[4] + f[13] * f[5] + f[14] * f[6] + f[15] * f[7];
    f[11] = f[12] * f[8] + f[13] * f[9] + f[14] * f[10] + f[15] * f[11];
    f[12] = f[3];
    f[3] = f[3] - f[3];
    f[13] = f[7];
    f[7] = f[7] - f[7];
    f[14] = f[11];
    f[11] = f[11] - f[11];
    f[3] = f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[3] * f[3];
    u[12] ^= kSignBit;
    f[7] = f[4] * f[4] + f[5] * f[5] + f[6] * f[6] + f[7] * f[7];
    u[13] ^= kSignBit;
    f[11] = f[8] * f[8] + f[9] * f[9] + f[10] * f[10] + f[11] * f[11];
    u[14] ^= kSignBit;
    f[3] = 1.0f / std::sqrt(f[3]);
    f[7] = 1.0f / std::sqrt(f[7]);
    f[11] = 1.0f / std::sqrt(f[11]);
    // Scale and transpose, with the original's order of moves (FPUL carries one element each time).
    f[1] = f[1] * f[3];
    f[4] = f[4] * f[7];
    f[2] = f[2] * f[3];
    g_cpu.fpul = u[1];
    f[8] = f[8] * f[11];
    u[1] = u[4];
    f[6] = f[6] * f[7];
    u[4] = g_cpu.fpul;
    f[9] = f[9] * f[11];
    g_cpu.fpul = u[2];
    f[0] = f[0] * f[3];
    u[2] = u[8];
    f[5] = f[5] * f[7];
    u[8] = g_cpu.fpul;
    f[10] = f[10] * f[11];
    g_cpu.fpul = u[6];
    f[12] = f[12] * f[3];
    u[6] = u[9];
    f[13] = f[13] * f[7];
    u[9] = g_cpu.fpul;
    f[14] = f[14] * f[11];
    f[3] = 0.0f;
    f[7] = f[7] - f[7];
    f[11] = 0.0f;
}

// gfx_set_default_float_table: XMTRX = the model matrix (the 16 words at 0C361FBC).
void gfx_load_model_matrix() {
    vector_unit::require_single_moves("gfx_set_default_float_table entered with FPSCR.SZ=1");
    vector_unit::load_matrix(kModelMatrix);
}

// gfx_screen_matrix_multiply_by_slot_matrix: XMTRX = S * (M * XMTRX), with M the slot's matrix (the pointer at
// 0C1AD32C + 8) and S the screen matrix buffer, one column at a time with four ftrv per product. The original
// passes through the shared multiply body: the front bank ends holding S (fr0..fr11; fr12..fr15 are saved on the
// stack and put back).
void gfx_screen_matrix_multiply_by_slot_matrix() {
    vector_unit::require_single_moves("gfx_screen_matrix_multiply_by_slot_matrix entered with FPSCR.SZ=1");
    constexpr int kWords = vector_unit::kMatrixWords, kFrontWordsLeft = 12;
    const uint32_t slotMatrix = load<uint32_t>(kSlotMatrixStack + 8);
    float m[kWords], s[kWords];
    for (int i = 0; i < kWords; ++i) m[i] = load<float>(slotMatrix + 4 * i);
    for (int i = 0; i < kWords; ++i) s[i] = load<float>(kScreenMatrix + 4 * i);
    for (int c = 0; c < 4; ++c) {
        const Vec4 product = vector_unit::transform(m, vector_unit::column(c));
        vector_unit::set_column(c, product);
    }
    for (int c = 0; c < 4; ++c) {
        const Vec4 product = vector_unit::transform(s, vector_unit::column(c));
        vector_unit::set_column(c, product);
    }
    for (int i = 0; i < kFrontWordsLeft; ++i) g_cpu.fr.f[i] = s[i];
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0299A0, gfx_mtx_rotate_x_u16_angle, game::gfx::gfx_mtx_rotate_x_u16_angle)
VS2_GAME_FUNCTION(0x0C029B50, gfx_mtx_rotate_y_u16_angle, game::gfx::gfx_mtx_rotate_y_u16_angle)
VS2_GAME_FUNCTION(0x0C029C10, gfx_mtx_rotate_z_u16_angle, game::gfx::gfx_mtx_rotate_z_u16_angle)
VS2_GAME_FUNCTION(0x0C029E70, gfx_mtx_scale_rows_by_vec3, game::gfx::gfx_mtx_scale_rows_by_vec3)
VS2_GAME_FUNCTION(0x0C028730, gfx_mtx_transform_point_xyz, game::gfx::gfx_mtx_transform_point_xyz)
VS2_GAME_FUNCTION(0x0C0288A0, gfx_mtx_invert_rigid_from_registers, game::gfx::gfx_mtx_invert_rigid_from_registers)
VS2_GAME_FUNCTION(0x0C114400, gfx_set_default_float_table, game::gfx::gfx_load_model_matrix)
VS2_GAME_FUNCTION(0x0C02B320, gfx_screen_matrix_multiply_by_slot_matrix, game::gfx::gfx_screen_matrix_multiply_by_slot_matrix)
