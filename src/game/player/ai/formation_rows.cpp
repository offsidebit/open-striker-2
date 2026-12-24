// A loop over the three rows handled by hud_draw_team_cell_row (tentatively a formation-row setter: it reads the row table at
// 0C192BD8 for its row index). What the four pass-through arguments are has not been established.
#include "abi.h"
#include "guest.h"
#include "hud/functions.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kRowCount = 3;

}  // namespace

// ai_set_three_rows: hud_draw_team_cell_row(a, b, row, c, d) for rows 0, 1 and 2. The original keeps its four arguments in its
// frame and reloads them for every call.
void set_three_rows(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    for (int32_t row = 0; row < kRowCount; ++row) {
        call::hud_draw_team_cell_row(a, b, row,
                                     c, d);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C089AA0, ai_set_three_rows, game::player::set_three_rows)
