// Functions of the graphics library that are a bare `rts`: the empty alternative gfx_set_fn_pair registers, and
// five two-instruction fragments next to the Kamui list-done and render-done callbacks (decoded as code; nothing
// is known to reach them).
#include "abi.h"

namespace vs2::game::gfx {

void gfx_empty_callback() {}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C026B70, gfx_fn_pair_empty_callback, game::gfx::gfx_empty_callback)
VS2_GAME_FUNCTION(0x0C04A0A0, gfx_unused_code_rts_list_done_minus8, game::gfx::gfx_empty_callback)
VS2_GAME_FUNCTION(0x0C04A0A4, gfx_unused_code_rts_list_done_minus4, game::gfx::gfx_empty_callback)
VS2_GAME_FUNCTION(0x0C04A0AC, gfx_unused_code_rts_list_done_plus4, game::gfx::gfx_empty_callback)
VS2_GAME_FUNCTION(0x0C04A076, gfx_unused_code_rts_render_done_plus4, game::gfx::gfx_empty_callback)
VS2_GAME_FUNCTION(0x0C04A07A, gfx_unused_code_rts_render_done_plus8, game::gfx::gfx_empty_callback)
