// A loop over the three rows handled by hud_draw_team_cell_row (tentatively a formation-row setter: it reads the row table at
// 0C192BD8 for its row index). What the four pass-through arguments are has not been established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetRow = 0x0C0896C0;  // hud_draw_team_cell_row(a, b, row, c) with d pushed as the fifth argument
constexpr int32_t kRowCount = 3;

}  // namespace

// ai_set_three_rows: hud_draw_team_cell_row(a, b, row, c, d) for rows 0, 1 and 2. The original keeps its four arguments in its
// frame and reloads them for every call.
void set_three_rows(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    constexpr uint32_t kLocalC = 0, kLocalA = 4, kLocalB = 8, kLocalD = 12;
    GuestFrame frame(64);  // two saved registers, the return address and 52 bytes of locals
    store<uint32_t>(frame[kLocalA], a);
    store<uint32_t>(frame[kLocalB], b);
    store<uint32_t>(frame[kLocalC], c);
    store<uint32_t>(frame[kLocalD], d);
    for (int32_t row = 0; row < kRowCount; ++row) {
        const PushedWords pushed{load<uint32_t>(frame[kLocalD])};
        call_game<void>(kSetRow, load<uint32_t>(frame[kLocalA]), load<uint32_t>(frame[kLocalB]), row,
                        load<uint32_t>(frame[kLocalC]));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C089AA0, ai_set_three_rows, game::player::set_three_rows)
