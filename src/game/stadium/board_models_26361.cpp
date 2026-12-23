// The stadium boards drawn with the models 26361/26362 and 26170/26171: their models and the two sides' team numbers.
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

// A board of this kind: its four models, where its two numbers go and how they are laid out.
struct Board {
    uint32_t firstModel, boardModel, thirdModel, fourthModel;
    uint32_t leftPosition, rightPosition, digits;
    uint32_t layout;
    float spacing;
};

// When the board is shown (word +28 or +32 of 0C2E4508 is 1) draws its models - the second at the board record,
// offset 0, not reversed -, then the two sides' team numbers (option side byte +18; side 1 first when the clock
// record's word +84 is 1), laid out along axis 1; the second number is a tail call.
static void draw_board(const Board& board, uint32_t record, ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4508;
    uint32_t rightSide;
    {
        GuestFrame frame(20);   // r13, r12, fr15, pr and the board word
        store<uint32_t>(frame[0], record);
        if (load<uint32_t>(kBoardShown + 28) != 1 && load<uint32_t>(kBoardShown + 32) != 1) return;
        call_game(kDrawSavedModel, board.firstModel);
        call_game(kDrawBoardModel, load<uint32_t>(frame[0]), board.boardModel, 0u, 0u);
        call_game(kDrawSavedModel, board.thirdModel);
        call_game(kDrawSavedModel, board.fourthModel);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t leftSide = sideOneFirst ? 1 : 0;
        rightSide = sideOneFirst ? 0 : 1;
        math::require_single_moves("stadium board models with FPSCR.SZ=1");
        place_at(board.leftPosition);
        call_game(kShowNumber, side_team_number(context, leftSide), board.layout, 1u, board.digits, board.spacing);
        place_at(board.rightPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, rightSide), board.layout, 1u, board.digits, board.spacing);
}

// stadium_draw_models_26361_26362 @0C0FC7C4
void draw_models_26361_26362(uint32_t record, ContextPointer context) {
    constexpr Board kBoard{26361,      26362,      26734,      26740, 0x0C177B80,
                           0x0C177B8C, 0x0C177B6A, 0,          0x1.0F5C28p+0f};   // 1.06 (0x3F87AE14)
    draw_board(kBoard, record, context);
}

// stadium_draw_models_26170_26171 @0C0FC4E2
void draw_models_26170_26171(uint32_t record, ContextPointer context) {
    constexpr Board kBoard{26170,      26171,      26713,      26714, 0x0C1758BC,
                           0x0C1758C8, 0x0C1758A6, 1,          0x1.1E1DA8p+0f};   // 1.11764 (0x3F8F0ED4)
    draw_board(kBoard, record, context);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FC7C4, stadium_draw_models_26361_26362, game::stadium::draw_models_26361_26362)
VS2_GAME_FUNCTION(0x0C0FC4E2, stadium_draw_models_26170_26171, game::stadium::draw_models_26170_26171)
