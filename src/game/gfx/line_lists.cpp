// Software-projected line lists (the pitch markings).
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {

// Draws the line list `list` with no option flags: continues into gfx_draw_line_list(list, 0).
void gfx_draw_line_list_default(uint32_t list) {
    call::gfx_draw_line_list.tail(list, 0u);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D3A0, gfx_draw_line_list_default, game::gfx::gfx_draw_line_list_default)
