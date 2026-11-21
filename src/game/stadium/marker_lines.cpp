// The pitch marker model and its line list.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {

// stadium_draw_section_marker_lines: the current matrix becomes a translation 0.01 above the ground; the marker model
// is drawn (25952 when the stadium kind byte, context +32 -> +0, is 12, else 28862) and, unless the match clock
// record's mode word (+10) is 3, the routine at 0C0F9E36 follows as a tail call (it reloads the view matrix and draws
// the line list 0C199F78).
void draw_section_marker_lines(ContextPointer context) {
    constexpr uint32_t kDrawModel = 0x0C1145A6;     // model_draw_index_unit(id)
    constexpr uint32_t kDrawLines = 0x0C0F9E36;     // view matrix, line states 2.0 / 64.0, gfx_draw_line_list_mod
    constexpr uint32_t kCtxStadium = 32, kCtxClock = 52, kClockMode = 10;
    constexpr uint8_t kKindAlternate = 12;
    constexpr uint32_t kModelAlternate = 25952, kModelDefault = 28862;
    constexpr int16_t kModeNoLines = 3;
    constexpr float kLift = 0x1.47AE14p-7f;         // 0.01 (0x3C23D70A)
    math::require_single_moves("stadium draw_section_marker_lines with FPSCR.SZ=1");

    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    math::store_column(m, 3, math::transform(m, {0.0f, kLift, 0.0f, 1.0f}));
    const uint8_t kind = load<uint8_t>(load<uint32_t>(context.address + kCtxStadium));
    {
        GuestFrame frame(8);    // saved fr15 and pr
        call_game(kDrawModel, kind == kKindAlternate ? kModelAlternate : kModelDefault);
    }
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode) == kModeNoLines) return;
    tail_call_game(kDrawLines);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F9EAC, stadium_draw_section_marker_lines, game::stadium::draw_section_marker_lines)
