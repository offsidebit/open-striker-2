// The numbers shown on the stadium boards.
#include <cstring>

#include "abi.h"
#include "math/current_matrix.h"
#include "gfx/vector_unit.h"
#include "hud/matrix_steps.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawSavedModel = 0x0C11462A;    // model_draw_index_saved_mtx(id)
constexpr uint32_t kShowNumber = 0x0C0FA66E;        // hud_show_number_2d(value, layout, axis, digits, spacing)
constexpr uint32_t kDrawBoardModel = 0x0C0FCD9C;    // (board record, model, a, b)
constexpr uint32_t kCtxStadium = 32, kCtxOptions = 12, kCtxClock = 52;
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

// stadium_board_draw_numbers_models_25635: draws the board models 25635, 26648 and 26654, the two sides' team numbers (option
// side byte +18; the side order swaps when the match clock record's word +84 is 1) at the positions 0C16EBEC and
// 0C16EBF8 with the digit models 0C16EC74, and ends with the board model 25636 of the stadium record (a tail call).
void draw_board_numbers_b(ContextPointer context) {
    constexpr uint32_t kModels[] = {25635, 26648, 26654};
    constexpr uint32_t kLeftPosition = 0x0C16EBEC, kRightPosition = 0x0C16EBF8;
    constexpr uint32_t kDigits = 0x0C16EC74;
    constexpr uint32_t kBoardModel = 25636;
    constexpr float kSpacing = -0x1.199998p+0f;  // -1.1 (0xBF8CCCCC)
    {
        GuestFrame frame(16);  // saved r12, r13, fr15 and pr
        for (uint32_t model : kModels) call_game(kDrawSavedModel, model);
        const bool sideZeroFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t leftSide = sideZeroFirst ? 0 : 1, rightSide = sideZeroFirst ? 1 : 0;
        math::require_single_moves("stadium draw_board_numbers_b with FPSCR.SZ=1");
        place_at(kLeftPosition);
        call_game(kShowNumber, side_team_number(context, leftSide), 0u, 0u, kDigits, kSpacing);
        place_at(kRightPosition);
        call_game(kShowNumber, side_team_number(context, rightSide), 0u, 0u, kDigits, kSpacing);
    }
    tail_call_game(kDrawBoardModel, load<uint32_t>(context.address + kCtxStadium), kBoardModel, 0u, 0u);
}

// stadium_board_draw_timer_numbers: draws the board models 25717 and 26655 (and 26660 outside match phase 25); outside
// phase 25 also the two sides' team numbers at 0C16EBB4 and 0C16EBC0 (digit models 0C16EBA0, spaced along z; side 1
// first when the clock record's word +84 is 1), then the match timer at 0C16EBCC (hud_show_timer) and the board model
// 25718 of the stadium record (a tail call).
void draw_board_timer_numbers(ContextPointer context) {
    constexpr uint32_t kTimerModel = 25717, kFrameModel = 26655, kNumbersModel = 26660, kBoardModel = 25718;
    constexpr uint32_t kLeftPosition = 0x0C16EBB4, kRightPosition = 0x0C16EBC0, kTimerPosition = 0x0C16EBCC;
    constexpr uint32_t kDigits = 0x0C16EBA0;
    constexpr uint32_t kShowTimer = 0x0C0FA70E;  // hud_show_timer(digits, layout, x, y, z)
    constexpr uint32_t kTimerDigits = 0x0C16EBD8;
    constexpr uint32_t kClockPhase = 16;
    constexpr int16_t kPhaseOpening = 25;
    constexpr float kSpacing = 0x1.e3c6a8p+1f;  // 3.7795 (0x4071E354)
    constexpr float kTimerOuter = 0x1.31e4f4p+1f;  // 2.3898 (0x4018F27A)
    constexpr float kTimerInner = 0x1.b1e4f6p+1f;  // 3.3898 (0x4058F27B)
    const auto phase = [&] { return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase); };
    {
        GuestFrame frame(16);  // saved r12, r13, fr15 and pr
        call_game(kDrawSavedModel, kTimerModel);
        call_game(kDrawSavedModel, kFrameModel);
        if (phase() != kPhaseOpening) call_game(kDrawSavedModel, kNumbersModel);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        math::require_single_moves("stadium draw_board_timer_numbers with FPSCR.SZ=1");
        if (phase() != kPhaseOpening) {
            place_at(kLeftPosition);
            call_game(kShowNumber, side_team_number(context, sideOneFirst ? 1 : 0), 0u, 1u, kDigits, kSpacing);
            place_at(kRightPosition);
            call_game(kShowNumber, side_team_number(context, sideOneFirst ? 0 : 1), 0u, 1u, kDigits, kSpacing);
        }
        place_at(kTimerPosition);
        call_game(kShowTimer, kTimerDigits, 1u, kTimerOuter, kTimerInner, kTimerOuter);
    }
    tail_call_game(kDrawBoardModel, load<uint32_t>(context.address + kCtxStadium), kBoardModel, 0u, 0u);
}

// stadium_board_draw_numbers_models_25540: draws the board models 25540, 26621 and 26633 and the two sides' team numbers at
// 0C16EB88 and 0C16EB94 (digit models 0C16EB74, spaced along z; side 1 first when the clock record's word +84 is
// 1), the second one as a tail call.
void draw_board_numbers_a(ContextPointer context) {
    constexpr uint32_t kModels[] = {25540, 26621, 26633};
    constexpr uint32_t kLeftPosition = 0x0C16EB88, kRightPosition = 0x0C16EB94;
    constexpr uint32_t kDigits = 0x0C16EB74;
    constexpr float kSpacing = 1.8f;  // 0x3FE66666
    uint32_t secondSide;
    {
        GuestFrame frame(16);  // saved r12, r13, fr15 and pr
        for (uint32_t model : kModels) call_game(kDrawSavedModel, model);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        secondSide = sideOneFirst ? 0 : 1;
        math::require_single_moves("stadium draw_board_numbers_a with FPSCR.SZ=1");
        place_at(kLeftPosition);
        call_game(kShowNumber, side_team_number(context, sideOneFirst ? 1 : 0), 0u, 1u, kDigits, kSpacing);
        place_at(kRightPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, secondSide), 0u, 1u, kDigits, kSpacing);
}

// stadium_board_draw_team_numbers: only when one of the section flags 0C2E4508 +8 / +12 is 1. Draws the board models
// 26345, 26721 and 26728 and two numbers at 0C176BC4 and 0C176BD0 (digit models 0C176BB0, spacing 0.7 along x; the
// second with layout 1): in match phase 21 the bytes of the 80-byte team-number rows 0C2E65BC (row = option byte
// +11, 40 bytes per side), otherwise the sides' team numbers - side 1 first when the clock record's word +84 is 1.
// The second number is a tail call.
void draw_board_team_numbers(ContextPointer context) {
    constexpr uint32_t kSectionFlags = 0x0C2E4508;
    constexpr uint32_t kModels[] = {26345, 26721, 26728};
    constexpr uint32_t kLeftPosition = 0x0C176BC4, kRightPosition = 0x0C176BD0;
    constexpr uint32_t kDigits = 0x0C176BB0;
    constexpr uint32_t kTeamNumberRows = 0x0C2E65BC, kRowSize = 80, kRowSideSize = 40;
    constexpr uint32_t kOptionRow = 11, kClockPhase = 16;
    constexpr int16_t kPhaseRows = 21;
    constexpr float kSpacing = 0x1.666666p-1f;  // 0.7 (0x3F333333)
    if (load<uint32_t>(kSectionFlags + 8) != 1 && load<uint32_t>(kSectionFlags + 12) != 1) return;

    const auto row_number = [&](uint32_t side) {
        const uint32_t row = load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionRow);
        return static_cast<uint32_t>(load<uint8_t>(kTeamNumberRows + kRowSize * row + kRowSideSize * side));
    };
    uint32_t second;
    {
        GuestFrame frame(20);  // saved r11..r13, fr15 and pr
        for (uint32_t model : kModels) call_game(kDrawSavedModel, model);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t firstSide = sideOneFirst ? 1 : 0, secondSide = sideOneFirst ? 0 : 1;
        const bool rows = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == kPhaseRows;
        math::require_single_moves("stadium draw_board_team_numbers with FPSCR.SZ=1");
        place_at(kLeftPosition);
        const uint32_t first = rows ? row_number(firstSide) : side_team_number(context, firstSide);
        call_game(kShowNumber, first, 0u, 0u, kDigits, kSpacing);
        place_at(kRightPosition);
        second = rows ? row_number(secondSide) : side_team_number(context, secondSide);
    }
    tail_call_game(kShowNumber, second, 1u, 0u, kDigits, kSpacing);
}

// stadium_draw_models_26681_26692 (context in r14): when the board is shown (word 0C2E4598 is 1) draws the models
// 26681 and 26692, then the two sides' team numbers (side 1 first when the clock record's word +84 is 1) at 0C1733C4
// and 0C1733D0 with the digit models 0C1733AE, spaced -1.4 along z; the second number is a tail call.
void draw_models_26681_26692(ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4598;
    constexpr uint32_t kFirstModel = 26681, kSecondModel = 26692;
    constexpr uint32_t kLeftPosition = 0x0C1733C4, kRightPosition = 0x0C1733D0, kDigits = 0x0C1733AE;
    constexpr float kSpacing = -0x1.666666p+0f;   // -1.4 (0xBFB33333)
    uint32_t rightSide;
    {
        GuestFrame frame(16);  // saved r12, r13, fr15 and pr
        if (load<uint32_t>(kBoardShown) != 1) return;
        call_game(kDrawSavedModel, kFirstModel);
        call_game(kDrawSavedModel, kSecondModel);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t leftSide = sideOneFirst ? 1 : 0;
        rightSide = sideOneFirst ? 0 : 1;
        math::require_single_moves("stadium_draw_models_26681_26692 with FPSCR.SZ=1");
        place_at(kLeftPosition);
        call_game(kShowNumber, side_team_number(context, leftSide), 0u, 1u, kDigits, kSpacing);
        place_at(kRightPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, rightSide), 0u, 1u, kDigits, kSpacing);
}

// stadium_draw_models_26119_26120(board) (context in r14): when the board is shown (word 0C2E4510 is 1) draws model
// 26119, the board's scrolled model 26120 (reversed, offset 0), models 26703 and 26712, the two sides' numbers at
// 0C1748E8 and 0C1748F4 with the digit models 0C1748D2 spaced 0.8045 along x - from the score table 0C2E65BC in match
// mode 21, else the option sides' byte +18, side 1 first when the clock record's word +84 is 1 - then the clock as
// four digits: the identity moved to (-6.7, 12, -64.6) and scaled by 0.8, gfx_set_ctx_1(0.8), the digits hour tens,
// hour units, minute tens, minute units with moves of 0.84, 1.24 and 0.84 along x between them. The clock mode byte
// 0C2DB4C6 picks the time as hud_show_timer does (0: scaled by 12, 1: by 6, each plus 5 hours; else as stored).
void draw_models_26119_26120(uint32_t board, ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4510;
    constexpr uint32_t kFirstModel = 26119, kScrolledModel = 26120, kThirdModel = 26703, kFourthModel = 26712;
    constexpr uint32_t kLeftPosition = 0x0C1748E8, kRightPosition = 0x0C1748F4, kDigits = 0x0C1748D2;
    constexpr uint32_t kClockMatchMode = 16, kScoreTable = 0x0C2E65BC, kScoreRow = 80, kScoreSide = 40;
    constexpr uint32_t kOptionsRow = 11, kCtxClockOwner = 36, kClockTime = 168;
    constexpr int16_t kTournamentMode = 21;
    constexpr uint32_t kClockMode = 0x0C2DB4C6;
    constexpr uint32_t kTimeScale = 0x0C093090;      // bcd_time_scale(time, factor)
    constexpr uint32_t kTimeAddHours = 0x0C093042;   // bcd_time_add_hours(time, hours)
    constexpr uint32_t kSetDrawScale = 0x0C02B420;   // gfx_set_ctx_1(value)
    constexpr uint32_t kDrawUnitModel = 0x0C1145A6;  // model_draw_index_unit(id)
    const auto bits = [](uint32_t word) {
        float value;
        std::memcpy(&value, &word, sizeof value);
        return value;
    };
    const float spacing = bits(0x3F4DF45D);           // 0.8045
    const float clockX = bits(0xC0D66666), clockY = bits(0x41400000), clockZ = bits(0xC2813333);   // -6.7, 12, -64.6
    const float clockScale = bits(0x3F4CCCCC);        // 0.8
    const float shortStep = bits(0x3F570A3D), longStep = bits(0x3F9EB851);                         // 0.84, 1.24

    GuestFrame frame(32);   // r13..r10, fr15, fr14, pr and the board word
    store<uint32_t>(frame[0], board);
    if (load<uint32_t>(kBoardShown) != 1) return;
    call_game(kDrawSavedModel, kFirstModel);
    call_game(kDrawBoardModel, load<uint32_t>(frame[0]), kScrolledModel, 1u, 0u);
    call_game(kDrawSavedModel, kThirdModel);
    call_game(kDrawSavedModel, kFourthModel);

    const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
    const uint32_t leftSide = sideOneFirst ? 1 : 0, rightSide = sideOneFirst ? 0 : 1;
    math::require_single_moves("stadium_draw_models_26119_26120 with FPSCR.SZ=1");
    const auto show = [&](uint32_t value) { call_game(kShowNumber, value, 0u, 0u, kDigits, spacing); };
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMatchMode) == kTournamentMode) {
        const auto score = [&](uint32_t side) {
            const uint32_t row = load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsRow);
            return static_cast<uint32_t>(load<uint8_t>(kScoreTable + kScoreRow * row + kScoreSide * side));
        };
        place_at(kLeftPosition);
        show(score(leftSide));
        place_at(kRightPosition);
        show(score(rightSide));
    } else {
        place_at(kLeftPosition);
        show(side_team_number(context, leftSide));
        place_at(kRightPosition);
        show(side_team_number(context, rightSide));
    }

    const uint8_t mode = load<uint8_t>(kClockMode);
    uint32_t time;
    if (mode == 0 || mode == 1) {
        const uint32_t stored = load<uint32_t>(load<uint32_t>(context.address + kCtxClockOwner) + kClockTime);
        time = call_game<uint32_t>(kTimeAddHours, call_game<uint32_t>(kTimeScale, stored, mode == 0 ? 12u : 6u), 5u);
    } else {
        time = load<uint32_t>(load<uint32_t>(context.address + kCtxClockOwner) + kClockTime);
    }

    gfx::vector_unit::load_identity();
    gfx::vector_unit::translate(clockX, clockY, clockZ);
    hud::matrix_steps::scale_columns(clockScale, clockScale, clockScale);
    call_game(kSetDrawScale, clockScale);
    const auto digit = [&](uint32_t shift) {
        call_game(kDrawUnitModel, static_cast<uint32_t>(load<uint16_t>(kDigits + 2 * ((time >> shift) & 0xF))));
    };
    digit(20);
    gfx::vector_unit::translate(shortStep, 0.0f, 0.0f);
    digit(16);
    gfx::vector_unit::translate(longStep, 0.0f, 0.0f);
    digit(12);
    gfx::vector_unit::translate(shortStep, 0.0f, 0.0f);
    digit(8);
}

// stadium_draw_models_26519(board) (context in r14): when the board is shown (word 0C2E4598 is 1) draws the board's
// scrolled model 26519 (offset 0, not reversed) and model 26750; outside match mode 25 (the clock record's s16 +16)
// also model 26752 and the two sides' team numbers (side 1 first when the clock record's word +84 is 1) at 0C1798AC
// and 0C1798B8 with the digit models 0C179896, spaced 1.17 along z; the second number is a tail call.
void draw_models_26519(uint32_t board, ContextPointer context) {
    constexpr uint32_t kBoardShown = 0x0C2E4598;
    constexpr uint32_t kScrolledModel = 26519, kSecondModel = 26750, kThirdModel = 26752;
    constexpr uint32_t kLeftPosition = 0x0C1798AC, kRightPosition = 0x0C1798B8, kDigits = 0x0C179896;
    constexpr int16_t kNoNumbersMode = 25;
    constexpr float kSpacing = 0x1.2b851ep+0f;   // 1.17 (0x3F95C28F)
    const auto mode = [&] { return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + 16); };
    uint32_t rightSide;
    {
        GuestFrame frame(16);  // saved r13, r12, fr15 and pr
        if (load<uint32_t>(kBoardShown) != 1) return;
        call_game(kDrawBoardModel, board, kScrolledModel, 0u, 0u);
        call_game(kDrawSavedModel, kSecondModel);
        if (mode() != kNoNumbersMode) call_game(kDrawSavedModel, kThirdModel);
        const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + 84) == 1;
        const uint32_t leftSide = sideOneFirst ? 1 : 0;
        rightSide = sideOneFirst ? 0 : 1;
        if (mode() == kNoNumbersMode) return;
        math::require_single_moves("stadium_draw_models_26519 with FPSCR.SZ=1");
        place_at(kLeftPosition);
        call_game(kShowNumber, side_team_number(context, leftSide), 0u, 1u, kDigits, kSpacing);
        place_at(kRightPosition);
    }
    tail_call_game(kShowNumber, side_team_number(context, rightSide), 0u, 1u, kDigits, kSpacing);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FBAE0, stadium_board_draw_numbers_models_25635, game::stadium::draw_board_numbers_b)
VS2_GAME_FUNCTION(0x0C0FB700, stadium_board_draw_timer_numbers, game::stadium::draw_board_timer_numbers)
VS2_GAME_FUNCTION(0x0C0FAF06, stadium_board_draw_numbers_models_25540, game::stadium::draw_board_numbers_a)
VS2_GAME_FUNCTION(0x0C0FC600, stadium_board_draw_team_numbers, game::stadium::draw_board_team_numbers)
VS2_GAME_FUNCTION(0x0C0FBFF2, stadium_draw_models_26681_26692, game::stadium::draw_models_26681_26692)
VS2_GAME_FUNCTION(0x0C0FC1D0, stadium_draw_models_26119_26120, game::stadium::draw_models_26119_26120)
VS2_GAME_FUNCTION(0x0C0FC9BA, stadium_draw_models_26519, game::stadium::draw_models_26519)
