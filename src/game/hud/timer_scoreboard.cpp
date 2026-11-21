// The scoreboard model of the match HUD: the two sides' numbers, the clock time in four digits and the scrolling
// band, drawn as 3D models placed through the current matrix (XMTRX).
//
// Register state: these routines keep their own values in fr12..fr15 (saved and restored), but no callee reads the
// front float bank beyond its arguments: the model drawers' apparent fr0..fr15 inputs are XMTRX, read after a bank
// swap (gfx_mtx_push, gfx_mtx_transpose), and hud_show_number_2d / gfx_set_ctx_1 / the BCD time helpers take only
// r4..r7 and fr4..fr6. So everything is handed over as arguments or through XMTRX, which is built here exactly as
// the originals build it.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "hud/matrix_steps.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;          // model_draw_index_unit(id)
constexpr uint32_t kDrawSavedModel = 0x0C11462A;     // model_draw_index_saved_mtx(id)
constexpr uint32_t kShowNumber = 0x0C0FA66E;         // hud_show_number_2d(value, layout, axis, digits, spacing)
constexpr uint32_t kShowTimer = 0x0C0FA70E;          // hud_show_timer(digits, vertical, first, second, third)
constexpr uint32_t kTimeScale = 0x0C093090;          // bcd_time_scale(time, factor)
constexpr uint32_t kTimeAddHours = 0x0C093042;       // bcd_time_add_hours(time, hours)
constexpr uint32_t kSetDrawScale = 0x0C02B420;       // gfx_set_ctx_1(value)

// Context words.
constexpr uint32_t kCtxOptions = 12, kCtxStadium = 32, kCtxClockOwner = 36, kCtxClock = 52;

using matrix_steps::place_at;

}  // namespace

// hud_show_timer(digits, vertical, first, second, third): draws the clock time (a BCD word hh:mm:ss at +168 of the
// record at context +36) as four digit models - hour tens, hour units, minute tens, minute units - from the model
// table `digits` (u16 per digit value). After each of the first three the current matrix moves by `first`,
// `second`, `third` along x, or along z when `vertical` is set. The clock mode byte 0C2DB4C6 selects how the time
// is shown: 0 scales it by 12, 1 by 6, each then shifted by 5 hours; any other value shows it as stored.
void show_timer(uint32_t digits, uint32_t vertical, float first, float second, float third, ContextPointer context) {
    constexpr uint32_t kClockMode = 0x0C2DB4C6;
    constexpr uint32_t kClockTime = 168;
    constexpr uint32_t kScaleMode0 = 12, kScaleMode1 = 6, kHourShift = 5;
    constexpr uint32_t kSavedBytes = 40;    // r9..r13, fr12..fr15, pr
    math::require_single_moves("hud_show_timer entered with FPSCR.SZ=1");
    GuestFrame frame(kSavedBytes);

    const uint8_t mode = load<uint8_t>(kClockMode);
    uint32_t time;
    if (mode == 0 || mode == 1) {
        const uint32_t stored = load<uint32_t>(load<uint32_t>(context.address + kCtxClockOwner) + kClockTime);
        const uint32_t scaled = call_game<uint32_t>(kTimeScale, stored, mode == 0 ? kScaleMode0 : kScaleMode1);
        time = call_game<uint32_t>(kTimeAddHours, scaled, kHourShift);
    } else {
        time = load<uint32_t>(load<uint32_t>(context.address + kCtxClockOwner) + kClockTime);
    }

    auto draw_digit = [&](uint32_t shift) {
        const uint32_t value = (time >> shift) & 0xF;
        call_game(kDrawModel, static_cast<uint32_t>(load<uint16_t>(digits + 2 * value)));
    };
    auto advance = [&](float step) {
        if (vertical == 0)
            gfx::vector_unit::translate(step, 0.0f, 0.0f);
        else
            gfx::vector_unit::translate(0.0f, 0.0f, step);
    };
    draw_digit(20);
    advance(first);
    draw_digit(16);
    advance(second);
    draw_digit(12);
    advance(third);
    draw_digit(8);
}

// hud_update_scoreboard: the board model 25859 (at the saved matrix), the two sides' numbers at 0C16EB50 and
// 0C16EB5C - from the score table 0C2E65BC in match mode 21, else the option sides' byte +18, left/right swapped
// when the clock record's word +84 is 1 - the clock at 0C16EB68, then the band's scroll offset (the stadium
// record's counter +20 / 7, in 1/512 steps over 1) written to four floats of the band record, and the band model
// 25850 drawn x-scaled by 1.2 (a tail call).
void update_scoreboard(ContextPointer context) {
    constexpr uint32_t kBoardModel = 25859, kBandModel = 25850;
    constexpr uint32_t kDigitModels = 0x0C16EB3C;
    constexpr uint32_t kFirstNumber = 0x0C16EB50, kSecondNumber = 0x0C16EB5C, kClockPosition = 0x0C16EB68;
    constexpr uint32_t kClockSwap = 84, kClockMatchMode = 16;
    constexpr int16_t kTournamentMode = 21;
    constexpr uint32_t kScoreTable = 0x0C2E65BC, kScoreRow = 80, kScoreSide = 40;   // u8 per row and side
    constexpr uint32_t kOptionsRow = 11;                                            // u8: row of the score table
    constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kSideNumber = 18;
    constexpr float kNumberSpacing = 0x1.bef9dap+0f;       // 1.746 (0x3FDF7CED)
    constexpr float kClockSpacing = 0x1.bef35p+0f;         // 1.7459 (0x3FDF79A8)
    constexpr float kClockColonSpacing = 0x1.2c467p+1f;    // 2.3459 (0x40162338)
    constexpr uint32_t kBandRecord = 0x0C31C0B4;           // pointer to the band's material record
    constexpr uint32_t kStadiumCounter = 20, kScrollDivisor = 7, kScrollMask = 1023;
    constexpr float kScrollUnit = 1024.0f;
    constexpr float kScrollPhase = 0x1.712dccp-2f;         // 0.3605 (0x3EB896E6)
    constexpr uint32_t kScrollFirst = 136, kScrollStride = 32;
    constexpr float kBandScale = 0x1.33a62cp+0f;           // 1.2018 (0x3F99D316)
    constexpr uint32_t kSavedBytes = 24;                   // r11..r13, fr14, fr15, pr
    math::require_single_moves("hud_update_scoreboard entered with FPSCR.SZ=1");
    {
        GuestFrame frame(kSavedBytes);
        call_game(kDrawSavedModel, kBoardModel);

        const bool swapped = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockSwap) == 1;
        const uint32_t firstSide = swapped ? 1 : 0, secondSide = swapped ? 0 : 1;
        auto show_number = [&](uint32_t value) {
            call_game(kShowNumber, value, 0u, 0u, kDigitModels, kNumberSpacing);
        };
        if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMatchMode) == kTournamentMode) {
            auto score = [&](uint32_t side) {
                const uint32_t row = load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsRow);
                return static_cast<uint32_t>(load<uint8_t>(kScoreTable + kScoreRow * row + kScoreSide * side));
            };
            place_at(kFirstNumber);
            show_number(score(firstSide));
            place_at(kSecondNumber);
            show_number(score(secondSide));
        } else {
            auto side_number = [&](uint32_t side) {
                const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
                const uint32_t entry = options + kOptionSides + kOptionSideSize * side;
                return static_cast<uint32_t>(load<uint8_t>(entry + kSideNumber));
            };
            place_at(kFirstNumber);
            show_number(side_number(firstSide));
            place_at(kSecondNumber);
            show_number(side_number(secondSide));
        }

        place_at(kClockPosition);
        call_game(kShowTimer, kDigitModels, 0u, kClockSpacing, kClockColonSpacing, kClockSpacing);

        const uint32_t counter = load<uint32_t>(load<uint32_t>(context.address + kCtxStadium) + kStadiumCounter);
        const uint32_t step = (game_udiv(counter, kScrollDivisor) << 1) & kScrollMask;
        g_cpu.fpul = step;
        const float offset = static_cast<float>(static_cast<int32_t>(step)) / kScrollUnit;
        const float shifted = offset + kScrollPhase;
        const uint32_t band = load<uint32_t>(kBandRecord) + kScrollFirst;
        store<float>(band, shifted);
        store<float>(band + kScrollStride, shifted);
        store<float>(band + 2 * kScrollStride, offset);
        store<float>(band + 3 * kScrollStride, offset);

        // Identity scaled by (1.2, 1, 1).
        gfx::vector_unit::load_identity();
        matrix_steps::scale_columns(kBandScale, 1.0f, 1.0f);
        call_game(kSetDrawScale, kBandScale);
    }
    tail_call_game(kDrawModel, kBandModel);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0FA70E, hud_show_timer, game::hud::show_timer)
VS2_GAME_FUNCTION(0x0C0FA87A, hud_update_scoreboard, game::hud::update_scoreboard)
