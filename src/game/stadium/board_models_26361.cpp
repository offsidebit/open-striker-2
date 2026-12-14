// The stadium board drawn with the models 26361 and 26362: its models and the two sides' team numbers.
#include <cstring>

#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawSavedModel = 0x0C11462A;    // model_draw_index_saved_mtx(id)
constexpr uint32_t kShowNumber = 0x0C0FA66E;        // hud_show_number_2d(value, layout, axis, digits, spacing)
constexpr uint32_t kDrawBoardModel = 0x0C0FCD9C;    // (board record, model, a, b)
constexpr uint32_t kCtxOptions = 12, kCtxClock = 52;
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kSideTeamNumber = 18;

// The rotation part of the current matrix becomes the identity and its translation the three floats at `position`;
// the bottom row is kept.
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

}  // namespace

// stadium_draw_models_26361_26362(board) (context in r14): when the board is shown (word +28 or +32 of 0C2E4508 is
// 1) draws model 26361, the board's model 26362 (offset 0, not reversed) and models 26734 and 26740, then the two
// sides' team numbers (option side byte +18; side 1 first when the clock record's word +84 is 1) at 0C177B80 and
// 0C177B8C with the digit models 0C177B6A, laid out along axis 1 and spaced 1.06; the second is a tail call.
void draw_models_26361_26362(uint32_t board, ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4508;
    constexpr uint32_t kFirstModel = 26361, kBoardModel = 26362, kThirdModel = 26734, kFourthModel = 26740;
    constexpr uint32_t kLeftPosition = 0x0C177B80, kRightPosition = 0x0C177B8C, kDigits = 0x0C177B6A;
    constexpr float kSpacing = 0x1.0F5C28p+0f;   // 1.06 (0x3F87AE14)
    uint32_t rightSide;
    {
        GuestFrame frame(20);   // r13, r12, fr15, pr and the board word
        store<uint32_t>(frame[0], board);
        if (load<uint32_t>(kBoardShown + 28) != 1 && load<uint32_t>(kBoardShown + 32) != 1) return;
        call_game(kDrawSavedModel, kFirstModel);
        call_game(kDrawBoardModel, load<uint32_t>(frame[0]), kBoardModel, 0u, 0u);
        call_game(kDrawSavedModel, kThirdModel);
        call_game(kDrawSavedModel, kFourthModel);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t leftSide = sideOneFirst ? 1 : 0;
        rightSide = sideOneFirst ? 0 : 1;
        math::require_single_moves("stadium_draw_models_26361_26362 with FPSCR.SZ=1");
        place_at(kLeftPosition);
        call_game(kShowNumber, side_team_number(context, leftSide), 0u, 1u, kDigits, kSpacing);
        place_at(kRightPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, rightSide), 0u, 1u, kDigits, kSpacing);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FC7C4, stadium_draw_models_26361_26362, game::stadium::draw_models_26361_26362)
