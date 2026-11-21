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

}  // namespace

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
