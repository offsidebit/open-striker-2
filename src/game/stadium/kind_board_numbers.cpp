// The own routine of the stadium of kind 5 (the second entry of the kind routine table 0C17AB00 that
// stadium_draw_kind_sections calls): its two board models and the two sides' team numbers.
#include <cstdint>

#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawSavedModel = 0x0C11462A;    // model_draw_index_saved_mtx(id)
constexpr uint32_t kShowNumber = 0x0C0FA66E;        // hud_show_number_2d(value, layout, axis, digits, spacing)
constexpr uint32_t kCtxOptions = 12, kCtxClock = 52;
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kSideTeamNumber = 18;
constexpr uint32_t kClockSideOrder = 84;            // word of the match clock record: 1 puts side 1 first

// The rotation part of the current matrix becomes the identity and its translation the three floats at `position`;
// the bottom row is kept.
void place_at(uint32_t position) {
    float* m = math::current_matrix();
    m[12] = load<float>(position);
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[13] = load<float>(position + 4);
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[14] = load<float>(position + 8);
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
}

uint32_t side_team_number(ContextPointer context, uint32_t side) {
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    return load<uint8_t>(options + kOptionSides + kOptionSideSize * side + kSideTeamNumber);
}

}  // namespace

// Only while stand section 32 is in view (its word in the section flags 0C2E4508 is 1): the board models 26693 and
// 26694 at the saved view matrix, then the two sides' team numbers (option side byte +18) with the digit models
// 0C173EFA, spaced along z, at the board positions 0C173F10 and 0C173F1C - side 1 first when the match clock
// record's word +84 is 1. The second number is a tail call.
//
// The routine is entered from stadium_draw_kind_sections only, which never leaves single-move mode; the original's
// float moves (including its save of fr15) assume FPSCR.SZ = 0.
void draw_kind5_board_numbers(ContextPointer context) {
    constexpr uint32_t kSectionInView = 0x0C2E4508 + 4 * 32;   // u32: 1 while section 32 is in view
    constexpr uint32_t kModels[] = {26693, 26694};
    constexpr uint32_t kFirstPosition = 0x0C173F10, kSecondPosition = 0x0C173F1C;
    constexpr uint32_t kDigits = 0x0C173EFA;
    constexpr uint32_t kLayoutAlwaysMove = 0, kAxisZ = 1;
    constexpr float kSpacing = -0x1.5742ap-1f;   // -0.6704302 (0xBF2BA150)
    math::require_single_moves("stadium draw_kind5_board_numbers entered with FPSCR.SZ=1");

    uint32_t secondSide;
    {
        GuestFrame frame(16);    // saved r12, r13, fr15 and pr
        if (load<uint32_t>(kSectionInView) != 1) return;
        for (uint32_t model : kModels) call_game(kDrawSavedModel, model);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockSideOrder) == 1;
        const uint32_t firstSide = sideOneFirst ? 1 : 0;
        secondSide = sideOneFirst ? 0 : 1;
        place_at(kFirstPosition);
        call_game(kShowNumber, side_team_number(context, firstSide), kLayoutAlwaysMove, kAxisZ, kDigits, kSpacing);
        place_at(kSecondPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, secondSide), kLayoutAlwaysMove, kAxisZ, kDigits, kSpacing);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FC0D0, stadium_draw_kind5_board_numbers, game::stadium::draw_kind5_board_numbers)
