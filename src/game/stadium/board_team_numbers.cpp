// A stadium board that shows the two sides' team numbers as two-digit models (the board of models 26445 / 26446).
#include "abi.h"
#include "gfx/vector_unit.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawUnitModel = 0x0C1145A6;     // model_draw_index_unit(id)
constexpr uint32_t kDrawSavedModel = 0x0C11462A;    // model_draw_index_saved_mtx(id)
constexpr uint32_t kDrawBoardModel = 0x0C0FCD9C;    // stadium_board_draw_scrolled_model(board, model, reversed, offset)
constexpr uint32_t kCtxOptions = 12, kCtxClock = 52;
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kSideTeamNumber = 18;

// The rotation part of the current matrix becomes the identity and its translation the three floats at `position`;
// the bottom row is kept (the original's frchg block; as in board_numbers.cpp).
void place_at(uint32_t position) {
    float* m = math::current_matrix();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    m[12] = load<float>(position), m[13] = load<float>(position + 4), m[14] = load<float>(position + 8);
}

uint32_t side_team_number(ContextPointer context, uint32_t side) {
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    return load<uint8_t>(options + kOptionSides + kOptionSideSize * side + kSideTeamNumber);
}

uint32_t digit_model(uint32_t digits, int32_t digit) {
    return load<uint16_t>(digits + 2 * static_cast<uint32_t>(digit));
}

}  // namespace

// stadium_draw_unit_by_div_mod: `value` (capped at 99) with the digit models of the u16 table `digits` - the tens
// digit (from 10 on) where the current matrix stands, then the matrix moved by the three floats at `unitsOffset`
// (in its own frame) and the units digit there (a tail call).
void draw_two_digit_number(int32_t value, uint32_t digits, uint32_t unitsOffset) {
    constexpr int32_t kLargest = 99;
    gfx::vector_unit::require_single_moves("stadium_draw_unit_by_div_mod entered with FPSCR.SZ=1");
    {
        const GuestFrame frame(20);   // r11..r13, pr and the table word
        store<uint32_t>(frame[0], digits);
        if (value > kLargest) value = kLargest;
        if (value >= 10) call_game(kDrawUnitModel, digit_model(digits, game_div(value, 10)));
        gfx::vector_unit::translate(load<float>(unitsOffset), load<float>(unitsOffset + 4),
                                    load<float>(unitsOffset + 8));
    }
    tail_call_game(kDrawUnitModel, digit_model(digits, game_mod(value, 10)));
}

// stadium_draw_models_26445_26446 (board record, on the match context): when the board is shown (word 0C2E4568 is
// 1) draws its scrolled models 26445 and 26446 (offset 1792), the model 26744 and, outside match phase 25, 26748
// and the two sides' team numbers (side 1 first when the clock record's word +84 is 1) at 0C178B38 and 0C178B44,
// the second a tail call.
void draw_team_number_board(uint32_t board, ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4568;
    constexpr uint32_t kFirstModel = 26445, kSecondModel = 26446, kSecondOffset = 1792;
    constexpr uint32_t kFrameModel = 26744, kLitModel = 26748;
    constexpr int16_t kReplayPhase = 25;
    constexpr uint32_t kLeftPosition = 0x0C178B38, kRightPosition = 0x0C178B44;
    constexpr uint32_t kDigits = 0x0C178B22, kUnitsOffset = 0x0C178B50;
    uint32_t secondSide;
    {
        const GuestFrame frame(16);   // r12, r13, pr and the board word
        store<uint32_t>(frame[0], board);
        if (load<uint32_t>(kBoardShown) != 1) return;
        call_game(kDrawBoardModel, board, kFirstModel, 0u, 0u);
        call_game(kDrawBoardModel, board, kSecondModel, 0u, kSecondOffset);
        call_game(kDrawSavedModel, kFrameModel);
        const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
        if (load<int16_t>(clock + 16) != kReplayPhase) call_game(kDrawSavedModel, kLitModel);
        const bool swapped = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t firstSide = swapped ? 1 : 0;
        secondSide = swapped ? 0 : 1;
        if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + 16) == kReplayPhase) return;
        math::require_single_moves("stadium_draw_models_26445_26446 with FPSCR.SZ=1");
        place_at(kLeftPosition);
        draw_two_digit_number(static_cast<int32_t>(side_team_number(context, firstSide)), kDigits, kUnitsOffset);
        place_at(kRightPosition);
    }
    draw_two_digit_number(static_cast<int32_t>(side_team_number(context, secondSide)), kDigits, kUnitsOffset);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FCD30, stadium_draw_unit_by_div_mod, game::stadium::draw_two_digit_number)
VS2_GAME_FUNCTION(0x0C0FC8D4, stadium_draw_models_26445_26446, game::stadium::draw_team_number_board)
