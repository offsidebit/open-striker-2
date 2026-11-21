// Software-projected line lists (the pitch markings).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Draws the line list `list` with no option flags: continues into gfx_draw_line_list(list, 0).
void gfx_draw_line_list_default(uint32_t list) {
    constexpr uint32_t kDrawLineList = 0x0C02D540;   // gfx_draw_line_list(list, flags)
    tail_call_game(kDrawLineList, list, 0u);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D3A0, gfx_draw_line_list_default, game::gfx::gfx_draw_line_list_default)
