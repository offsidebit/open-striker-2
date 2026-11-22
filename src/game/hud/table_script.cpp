// The timed script of the table screen: once per second (a multiple of 60 frames) it reveals the next
// part of the screen, drawing the heading and rows of the table through hud_table_draw_heading and
// hud_table_draw_row.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawHeading = 0x0C0CC90E;      // hud_table_draw_heading(variant)
constexpr uint32_t kDrawRow = 0x0C0CC98C;          // hud_table_draw_row(row, variant)
constexpr int32_t kFramesPerStep = 60;
constexpr int32_t kRowsPerHalf = 5;                // rows 0..4 and 5..9

}  // namespace

// hud_table_script_step @0C0CC81A: `frame` is the screen's frame counter. Only on whole seconds (second = frame / 60)
// does anything happen:
//   2          heading 1, then row 0 as the final call
//   3, 4, 5, 6 row 1, 2, 3, 4
//   8          heading 1, rows 0-4 one by one, then row 5 as the final call
//   9, 10, 11, 12  row 6, 7, 8, 9
//   14         heading 0, then rows 5-9
// The final call of each case is a tail call; its second argument 1 is the row's "revealed" variant while
// the rows of the sweep cases (8 and 14) use 0.
void table_script_step(uint32_t frame) {
    constexpr int32_t kRevealed = 1, kBare = 0;
    const int32_t counter = static_cast<int32_t>(frame);
    uint32_t finalRow;
    {
        GuestFrame guest(16);    // three saved registers and pr
        if (game_mod(counter, kFramesPerStep) != 0) return;
        switch (game_div(counter, kFramesPerStep)) {
            case 2:
                call_game(kDrawHeading, 1u);
                finalRow = 0;
                break;
            case 3: finalRow = 1; break;
            case 4: finalRow = 2; break;
            case 5: finalRow = 3; break;
            case 6: finalRow = 4; break;
            case 8:
                call_game(kDrawHeading, 1u);
                for (int32_t row = 0; row < kRowsPerHalf; ++row) {
                    call_game(kDrawRow, static_cast<uint32_t>(row), static_cast<uint32_t>(kBare));
                }
                finalRow = 5;
                break;
            case 9: finalRow = 6; break;
            case 10: finalRow = 7; break;
            case 11: finalRow = 8; break;
            case 12: finalRow = 9; break;
            case 14:
                call_game(kDrawHeading, 0u);
                for (int32_t row = kRowsPerHalf; row < 2 * kRowsPerHalf; ++row) {
                    call_game(kDrawRow, static_cast<uint32_t>(row), static_cast<uint32_t>(kBare));
                }
                return;
            default: return;
        }
    }
    tail_call_game(kDrawRow, finalRow, static_cast<uint32_t>(kRevealed));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CC81A, hud_table_script_step, game::hud::table_script_step)
