// Loading the current matrix (XMTRX, the FPU's back bank) from memory.
//
// The two originals differ only in how they reach the back bank: one swaps banks (frchg) around sixteen single
// loads, the other loads the XD register pairs after `fschg`. Both leave FPSCR as they found it, and both are
// entered with FPSCR.SZ = 0 (FPU-mode audit); with SZ = 1 their moves would do something else, so that is refused.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kMatrixStackTop = 0x0C1AD308 + 8;   // gfx_matrix_stack: where the next push stores

}  // namespace

// Loads the 16 floats at `source` into XMTRX (the matrix stack's top entry when `source` is 0).
void gfx_mtx_load_current(uint32_t source) {
    vector_unit::require_single_moves("gfx_mtx_load_current entered with FPSCR.SZ=1");
    vector_unit::load_matrix(source != 0 ? source : load<uint32_t>(kMatrixStackTop));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C029060, gfx_mtx_load_current, game::gfx::gfx_mtx_load_current)
VS2_GAME_FUNCTION(0x0C0290D0, gfx_mtx_load_current_xd, game::gfx::gfx_mtx_load_current)
