// Two-digit numbers drawn as digit models (stadium boards and the like).
#include "abi.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {

// hud_show_number_2d(value, layout, axis, digitModels, spacing): draws `value` clamped to 99 with the u16 model ids
// of `digitModels` (one per digit). The tens digit, when there is one, is drawn at the current matrix; the matrix
// then moves `spacing` along x (axis 0) or z (any other axis) - always for layout 0, for layout 1 only when there was
// a tens digit, never otherwise - and the units digit is drawn there (a tail call). The move is not undone.
void show_number_2d(int32_t value, int32_t layout, int32_t axis, uint32_t digitModels, float spacing) {
    constexpr uint32_t kDrawModel = 0x0C1145A6;    // model_draw_index_unit(id)
    constexpr int32_t kMaxValue = 99, kBase = 10;
    constexpr int32_t kLayoutAlwaysMove = 0, kLayoutMoveAfterTens = 1;
    const auto digit_model = [&](int32_t digit) {
        return static_cast<uint32_t>(load<uint16_t>(digitModels + 2 * static_cast<uint32_t>(digit)));
    };

    if (value > kMaxValue) value = kMaxValue;
    {
        GuestFrame frame(32);    // saved r12, r13, fr14, fr15, pr and 12 bytes of locals
        if (value >= kBase) call_game(kDrawModel, digit_model(game_div(value, kBase)));
        if (layout == kLayoutAlwaysMove || (layout == kLayoutMoveAfterTens && value >= kBase)) {
            math::require_single_moves("hud show_number_2d with FPSCR.SZ=1");
            float* m = math::current_matrix();
            const math::Vec4 step =
                axis == 0 ? math::Vec4{spacing, 0.0f, 0.0f, 1.0f} : math::Vec4{0.0f, 0.0f, spacing, 1.0f};
            math::store_column(m, 3, math::transform(m, step));
        }
    }
    tail_call_game(kDrawModel, digit_model(game_mod(value, kBase)));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0FA66E, hud_show_number_2d, game::hud::show_number_2d)
