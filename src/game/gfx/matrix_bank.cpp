// Small routines that build or read the current matrix in the FPU's matrix bank (XMTRX) directly: identity,
// rotations given as sine/cosine or as binary angles, and copies of the bank to memory.
//
// The originals are hand-written assembly working on whole FPU registers (bank swaps, pair moves after `fschg`);
// the versions here do the same arithmetic on XMTRX (gfx/vector_unit.h) and leave FPSCR as they found it, as the
// originals do. What they leave in the front bank's scratch registers is not kept.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

using math::fsca_sin_cos;
using math::SineCosine;

constexpr uint32_t kMatrixStackTop = 0x0C1AD308 + 8;   // gfx_matrix_stack: where the next push stores
constexpr uint32_t kModelMatrix = 0x0C361FBC;          // render state +128: matrix models are drawn relative to
constexpr uint32_t kSavedViewMatrix = 0x0C362248;      // second copy kept by gfx_save_matrix_pair
constexpr uint32_t kMatrixPush = 0x0C0297D0, kMatrixPop = 0x0C029780;
constexpr uint32_t kSelectMatrixStack = 0x0C029370;    // camera_select_matrix_stack(slot)
constexpr uint32_t kCameraLookAt = 0x0C028E10;         // camera_look_at(eye, target, roll)
constexpr uint32_t kSaveMatrixPair = 0x0C1143A6;

// `destination`, or the matrix stack's top entry when it is 0.
uint32_t store_destination(uint32_t destination) {
    return destination != 0 ? destination : load<uint32_t>(kMatrixStackTop);
}

}  // namespace

// XMTRX = identity.
void gfx_mtx_load_identity() {
    vector_unit::require_single_moves("gfx_mtx_load_identity entered with FPSCR.SZ=1");
    vector_unit::load_identity();
}

// current = current * RotX, current = current * RotY, for a rotation given by its sine and cosine.
void gfx_mtx_rotate_x_sincos(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_x_sincos entered with FPSCR.SZ=1");
    vector_unit::rotate_x(s, c);
}
void gfx_mtx_rotate_y_sincos(float s, float c) {
    vector_unit::require_single_moves("gfx_mtx_rotate_y_sincos entered with FPSCR.SZ=1");
    vector_unit::rotate_y(s, c);
}

// Stores the current matrix at `destination` (the matrix stack's top entry when 0) and returns where. The two
// copies of this routine differ only in how they reach XMTRX (a bank swap, or pair moves from the XD registers).
uint32_t gfx_mtx_store_current(uint32_t destination) {
    vector_unit::require_single_moves("gfx_mtx_store_current entered with FPSCR.SZ=1");
    const uint32_t target = store_destination(destination);
    vector_unit::store_matrix(target);
    return target;
}

// current = current * M for the 16 floats at `columns` (column-major), the way the library's vector routines
// leave it: the four products are built in the front bank and `frchg` makes that bank the matrix bank, so
// FPSCR.FR ends up flipped, the old matrix's first 12 elements stay behind in fr0..fr11, and fr12..fr15 are put
// back to the caller's values (the original saves them on the stack around the swap).
void gfx_mtx_post_multiply(uint32_t columns) {
    vector_unit::require_single_moves("gfx_mtx_post_multiply entered with FPSCR.SZ=1");
    constexpr int kFirstSaved = 12, kSavedCount = 4;
    vector_unit::Vec4 product[4];
    for (int c = 0; c < 4; ++c) {
        const uint32_t v = columns + 16 * c;
        product[c] =
            vector_unit::transform({load<float>(v), load<float>(v + 4), load<float>(v + 8), load<float>(v + 12)});
    }
    uint32_t saved[kSavedCount];
    for (int i = 0; i < kSavedCount; ++i) saved[i] = g_cpu.fr.u[kFirstSaved + i];
    for (int c = 0; c < 4; ++c) {
        float* f = g_cpu.fr.f + 4 * c;
        f[0] = product[c].x, f[1] = product[c].y, f[2] = product[c].z, f[3] = product[c].w;
    }
    set_fpscr(&g_cpu, g_cpu.fpscr ^ FPSCR_FR);   // frchg
    for (int i = 0; i < kSavedCount; ++i) g_cpu.fr.u[kFirstSaved + i] = saved[i];
}

// Loads XMTRX from the 16 words at `source`, reordering each 4-word column (s0, s1, s2, s3) into
// (s3, s0, s1, -s3): the third word is not used, and the fourth goes to the first row and, negated (sign bit
// flipped), to the last.
void gfx_mtx_load_rotated_neg(uint32_t source) {
    vector_unit::require_single_moves("gfx_mtx_load_rotated_neg entered with FPSCR.SZ=1");
    constexpr uint32_t kSignBit = 0x80000000;
    for (int column = 0; column < 4; ++column) {
        const uint32_t s = source + 16 * column;
        uint32_t* m = g_cpu.xf.u + 4 * column;
        m[1] = load<uint32_t>(s + 0);
        m[2] = load<uint32_t>(s + 4);
        const uint32_t fourth = load<uint32_t>(s + 12);
        m[3] = fourth ^ kSignBit;
        m[0] = fourth;
    }
}

// Saves the current matrix as the model matrix (0C361FBC) and as the second copy at 0C362248; returns the
// latter's address.
uint32_t gfx_save_matrix_pair() {
    vector_unit::require_single_moves("gfx_save_matrix_pair entered with FPSCR.SZ=1");
    vector_unit::store_matrix(kModelMatrix);
    vector_unit::store_matrix(kSavedViewMatrix);
    return kSavedViewMatrix;
}

// Resets the model matrix to the identity, with matrix stack slot 1 selected around the store; the current
// matrix is pushed first and restored at the end (the original pops by tail call).
void gfx_reset_model_matrix() {
    vector_unit::require_single_moves("gfx_reset_model_matrix entered with FPSCR.SZ=1");
    {
        GuestFrame frame(4);   // pr
        call_game(kMatrixPush, 0);
        call_game(kSelectMatrixStack, 1);
        vector_unit::load_identity();
        vector_unit::store_matrix(kModelMatrix);
        call_game(kSelectMatrixStack, 1);
    }
    tail_call_game(kMatrixPop, 1);
}

// Makes the current matrix a camera at `object` looking at the point 24 bytes into it (roll 0), starting from
// the identity, and saves it with gfx_save_matrix_pair (tail call).
void gfx_camera_look_at_obj_save(uint32_t object) {
    vector_unit::require_single_moves("gfx_camera_look_at_obj_save entered with FPSCR.SZ=1");
    constexpr uint32_t kTarget = 24;
    vector_unit::load_identity();
    {
        GuestFrame frame(8);   // pr and the argument
        call_game(kCameraLookAt, object, object + kTarget, 0);
    }
    tail_call_game(kSaveMatrixPair);
}

// XMTRX's 3x3 part becomes the identity (the fourth row and column are kept), then it is turned by the model's
// heading (binary angle in the low half of the word at `record` +44) about Y, and by the three 16-bit angles at
// `angles` - about Y by angles[1], about Z by angles[0], about X by angles[2], in that order.
void gfx_mtx_load_heading_euler(uint32_t record, uint32_t angles) {
    vector_unit::require_single_moves("gfx_mtx_load_heading_euler entered with FPSCR.SZ=1");
    constexpr uint32_t kHeading = 44;
    float* m = vector_unit::xmtrx();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;

    const SineCosine heading = fsca_sin_cos(load<uint32_t>(record + kHeading));
    vector_unit::rotate_y(heading.sin, heading.cos);
    const SineCosine yaw = fsca_sin_cos(load<uint16_t>(angles + 2));
    vector_unit::rotate_y(yaw.sin, yaw.cos);
    const SineCosine roll = fsca_sin_cos(load<uint16_t>(angles + 0));
    vector_unit::rotate_z(roll.sin, roll.cos);
    const SineCosine pitch = fsca_sin_cos(load<uint16_t>(angles + 4));
    vector_unit::rotate_x(pitch.sin, pitch.cos);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0A9F88, gfx_mtx_load_heading_euler, game::gfx::gfx_mtx_load_heading_euler)
VS2_GAME_FUNCTION(0x0C029F80, gfx_mtx_load_identity, game::gfx::gfx_mtx_load_identity)
VS2_GAME_FUNCTION(0x0C0299D0, gfx_mtx_rotate_x_sincos, game::gfx::gfx_mtx_rotate_x_sincos)
VS2_GAME_FUNCTION(0x0C029B80, gfx_mtx_rotate_y_sincos, game::gfx::gfx_mtx_rotate_y_sincos)
VS2_GAME_FUNCTION(0x0C028900, gfx_mtx_store_current, game::gfx::gfx_mtx_store_current)
VS2_GAME_FUNCTION(0x0C0289F0, gfx_mtx_store_current_xd, game::gfx::gfx_mtx_store_current)
VS2_GAME_FUNCTION(0x0C029420, gfx_mtx_post_multiply, game::gfx::gfx_mtx_post_multiply)
VS2_GAME_FUNCTION(0x0C02B450, gfx_mtx_load_rotated_neg, game::gfx::gfx_mtx_load_rotated_neg)
VS2_GAME_FUNCTION(0x0C1143A6, gfx_save_matrix_pair, game::gfx::gfx_save_matrix_pair)
VS2_GAME_FUNCTION(0x0C11433E, gfx_reset_model_matrix, game::gfx::gfx_reset_model_matrix)
VS2_GAME_FUNCTION(0x0C1144D2, gfx_reset_model_matrix_thunk, game::gfx::gfx_reset_model_matrix)
VS2_GAME_FUNCTION(0x0C076E9C, gfx_camera_look_at_obj_save, game::gfx::gfx_camera_look_at_obj_save)
