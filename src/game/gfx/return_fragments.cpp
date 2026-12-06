// Return instructions of the graphics library that the code reaches as if they were functions:
//
//   0C028D6C, 0C028DB0, 0C028E04: the closing `rts` of three small loaders (0C028D20, 0C028D70, 0C028DC0) that put a
//     3x3 / 3x4 matrix at r4 into the back bank (frchg ... frchg); with r4 = 0 they jump (`jmp`) to their own `rts`
//     through a literal word, so the `rts` is a jump target. The loaders themselves are not referenced anywhere.
//   0C03C3C0: `rts; pref @r0`, the end of the modifier-volume helper modifier_volume_emit_cap_triangle (0C03C3A8),
//     whose address appears only in two literal words nothing loads (0C03C46C, 0C054570). The prefetch matters when
//     r0 is a store-queue address (it flushes the queue), so it is kept.
#include <cstdint>

#include "abi.h"

namespace vs2::game::gfx {

void gfx_return_only() {}

// rts; pref @r0
void gfx_return_prefetch_r0(Sh4Ctx& cpu) { mem_pref(cpu.r[0]); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C028D6C, gfx_mtx_load_xd_3x3_return, game::gfx::gfx_return_only)
VS2_GAME_FUNCTION(0x0C028DB0, gfx_mtx_load_xd_3x4_return, game::gfx::gfx_return_only)
VS2_GAME_FUNCTION(0x0C028E04, gfx_mtx_load_xd_4x3_return, game::gfx::gfx_return_only)
VS2_GAME_FUNCTION(0x0C03C3C0, modifier_volume_emit_cap_triangle_tail, game::gfx::gfx_return_prefetch_r0)
