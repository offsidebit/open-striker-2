// State 1 of the session (league) match setup screen (match_setup_screen.cpp): the record of the team at the ranking
// cursor. The team's flag and name, a 3 x 7 grid of slots (the slots past the team count shaded), the totals (goals
// for and against, won, drawn, lost) and one row per opponent (hud_draw_unit_row_full), 21 rows a page; the pad's
// up/down scrolls the page by 3 rows, button 4 returns to the table.
//
// The session record (see match_setup_screen.cpp): s8 team count +1, cursor row +4, s8 scroll +6, frame counter +13,
// the head-to-head cells from +17 (117 bytes a team, 3 a cell {goals for, goals against, result}), per team
// {mark, team code} from +6064, the ranking from +6182.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(pad)
constexpr uint32_t kPlayEffect = 0x0C11603E;         // snd_play_se_command_2(effect)
constexpr uint32_t kButton4Free = 0x0C1157E0;        // input_button_4_free(pad)
constexpr uint32_t kDrawNumber = 0x0C0841D4;         // hud_draw_number_3_digits(value, x, y, z)
constexpr uint32_t kDrawNumber2 = 0x0C0842B2;        // hud_draw_number_2_digits(value, x, y, z)
constexpr uint32_t kDrawOpponentRow = 0x0C084358;    // hud_draw_opponent_row(row, team code, for, against; result)

constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kRepeatCounter = 0x0C345FA4;      // s8 frames a direction is held (auto-repeat)
constexpr uint32_t kSpriteVariant = 0x0C2DB4B4;      // nonzero: the alternative result sprites
constexpr uint32_t kTeamCrestAssets = 0x0C12E604;    // s16 per team code, 8 bytes a team
constexpr uint32_t kTeamTitleAssets = 0x0C12DB50;    // s16 per team code
constexpr uint32_t kTeamNameAssets = 0x0C12DB00;     // s16 per team code
constexpr uint32_t kDigitAssets = 0x0C12DC52;        // s16 per digit

// Record fields.
constexpr uint32_t kState = 0, kTeams = 1, kCursor = 4, kScroll = 6, kFrames = 13;
constexpr uint32_t kCells = 17, kRowBytes = 117, kCellBytes = 3;
constexpr uint32_t kMarks = 6064, kRanking = 6182;
// A head-to-head cell.
constexpr uint32_t kGoalsFor = 0, kGoalsAgainst = 1, kResult = 2;

// Context (r14) fields.
constexpr uint32_t kPadObject = 12, kClockObject = 52, kHeld = 60, kPressed = 68;

constexpr float kOne = 1.0f;
constexpr float kDepth = 0x1.04d55p-9f;         // 0x3B026AA8
constexpr float kSlotDepth = 0x1.057d14p-9f;    // 0x3B02BE8A
constexpr float kSlotBarDepth = 0x1.05d0f8p-9f; // 0x3B02E87C
constexpr float kRowDepth = 0x1.0385c4p-9f;     // 0x3B01C2E2
constexpr float kPulseBase = 0x1.999998p-2f;    // 0x3ECCCCCC (0.4 rounded down)

constexpr int32_t kRowsPerPage = 21, kRowsPerLine = 3;
constexpr uint32_t kScrollEffect = 292;

int32_t byte_at(uint32_t address) { return load<int8_t>(address); }
uint32_t asset_at(uint32_t table, int32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(index))));
}

void draw_unit(uint32_t asset, float x, float y, float z) { call_game(kDrawUnitSprite, asset, x, y, z); }
void draw_alpha(uint32_t asset, float x, float y, float sx, float sy, float z, float alpha) {
    call_game(kDrawSpriteAlpha, asset, x, y, sx, sy, z, alpha);
}
void play(uint32_t effect) { call_game(kPlayEffect, effect); }

// A pad's bits in the context's button words: pad numbers 1 and 2 (bit 0 / bit 1 of pad + 1) at the low and the
// high half.
uint32_t pad_mask(int32_t pad, uint32_t bits) {
    const uint32_t p = static_cast<uint32_t>(pad + 1);
    return ((p & 1) != 0 ? bits : 0) | ((p & 2) != 0 ? bits << 16 : 0);
}

// The blinking alpha: the clock (context +52 -> +44) modulo 60, minus 30, |.| / 50 + 0.4.
float pulse_alpha(uint32_t context) {
    const uint32_t clock = load<uint32_t>(load<uint32_t>(context + kClockObject) + 44);
    const int32_t phase = game_mod(static_cast<int32_t>(clock), 60) - 30;
    return std::fabs(static_cast<float>(phase)) / 50.0f + kPulseBase;
}

// A direction: just pressed while the repeat counter is 0, or held at the counter's repeat step 15.
bool direction(uint32_t context, uint32_t mask) {
    if ((load<uint32_t>(context + kPressed) & mask) != 0 && byte_at(kRepeatCounter) == 0) return true;
    return (load<uint32_t>(context + kHeld) & mask) != 0 && byte_at(kRepeatCounter) == 15;
}

// The auto-repeat counter: counts while a direction is held, restarts on a press, wraps 9..15 back into 8..15.
void update_repeat_counter(uint32_t context, int32_t pad) {
    const uint32_t mask = pad_mask(pad, 0xF0);
    if ((load<uint32_t>(context + kHeld) & mask) != 0)
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(byte_at(kRepeatCounter) + 1));
    else
        store<uint8_t>(kRepeatCounter, 0);
    if ((load<uint32_t>(context + kPressed) & mask) != 0) store<uint8_t>(kRepeatCounter, 0);
    if (byte_at(kRepeatCounter) > 8) {
        int32_t over = byte_at(kRepeatCounter) - 8;
        over = over >= 0 ? (over & 7) : -((-over) & 7);
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(over + 8));
    }
}

// The team at the ranking cursor (its index).
int32_t cursor_team(uint32_t record) {
    return byte_at(record + kRanking + static_cast<uint32_t>(byte_at(record + kCursor)));
}
uint32_t cell_address(uint32_t record, int32_t team, int32_t opponent) {
    return record + kCells + static_cast<uint32_t>(team * static_cast<int32_t>(kRowBytes)) +
           static_cast<uint32_t>(opponent * static_cast<int32_t>(kCellBytes));
}
int32_t team_code(uint32_t record, int32_t team) {
    return byte_at(record + kMarks + 2 * static_cast<uint32_t>(team) + 1);
}

// One digit sprite.
void draw_digit(int32_t digit, float x, float y, float z) { draw_unit(asset_at(kDigitAssets, digit), x, y, z); }

}  // namespace

// hud_draw_number_3_digits (0C0841D4): `value` clamped to 999, drawn with one digit sprite per digit: three
// digits at x - 16, x and x + 16, two at x - 8 and x + 8, one at x.
void draw_number_3_digits(int32_t value, float x, float y, float z) {
    constexpr uint32_t kFrameBytes = 40;   // r8..r13, fr13..fr15 and pr
    constexpr int32_t kMax = 999;
    GuestFrame frame(kFrameBytes);
    if (value > kMax) value = kMax;
    const int32_t tens = game_div(value, 10);
    const int32_t units = game_mod(value, 10);
    if (value > 99) {
        draw_digit(game_div(value, 100), x + -16.0f, y, z);
        draw_digit(game_mod(tens, 10), x, y, z);
        x = x + 16.0f;
        draw_digit(units, x, y, z);
    } else if (value > 9) {
        draw_digit(tens, x + -8.0f, y, z);
        x = x + 8.0f;
        draw_digit(units, x, y, z);
    } else {
        draw_digit(units, x, y, z);
    }
}

// hud_draw_number_2_digits (0C0842B2): `value` clamped to 99: two digits at x - 8 and x + 8, one at x.
void draw_number_2_digits(int32_t value, float x, float y, float z) {
    constexpr uint32_t kFrameBytes = 32;   // r10..r13, fr13..fr15 and pr
    constexpr int32_t kMax = 99;
    GuestFrame frame(kFrameBytes);
    if (value > kMax) value = kMax;
    const int32_t units = game_mod(value, 10);
    if (value > 9) {
        draw_digit(game_div(value, 10), x + -8.0f, y, z);
        x = x + 8.0f;
        draw_digit(units, x, y, z);
    } else {
        draw_digit(units, x, y, z);
    }
}

// hud_draw_opponent_row (0C084358): one opponent's row of the team record, at row `row` of the page (three rows a
// line, 192 pixels apart; lines 32 pixels apart from y 192): a frame, the opponent's name, the score ("for - against",
// or two dashes when the result is 0 = not played yet) and the result's sprite. The result is the fifth argument, on
// the stack.
void draw_opponent_row(int32_t row, int32_t teamCode, int32_t goalsFor, int32_t goalsAgainst) {
    const int32_t result = stack_argument<int32_t>(0);
    constexpr uint32_t kFrameBytes = 36;   // r12, r13, fr13..fr15, pr and the three spilled arguments
    constexpr uint32_t kRowFrame = 19758, kDash = 19743;
    GuestFrame frame(kFrameBytes);
    store<int32_t>(frame[0], teamCode);
    store<int32_t>(frame[8], goalsFor);
    store<int32_t>(frame[4], goalsAgainst);
    float x = 32.0f;
    {
        const float column_step = 192.0f;
        x = column_step * static_cast<float>(game_mod(row, kRowsPerLine)) + x;   // fmac
    }
    float y = 192.0f;
    {
        const float line_step = 32.0f;
        y = line_step * static_cast<float>(game_div(row, kRowsPerLine)) + y;     // fmac
    }
    draw_unit(kRowFrame, x, y, kDepth);
    draw_unit(asset_at(kTeamNameAssets, teamCode), x, y, kRowDepth);
    draw_unit(kDash, x + 96.0f, y, kRowDepth);
    if (result == 0) {
        draw_unit(kDash, x + 76.0f, y, kRowDepth);
        draw_unit(kDash, x + 116.0f, y, kRowDepth);
    } else {
        call_game(kDrawNumber2, goalsFor, x + 72.0f, y, kRowDepth);
        call_game(kDrawNumber2, goalsAgainst, x + 112.0f, y, kRowDepth);
    }
    const float result_x = x + 152.0f;
    uint32_t sprite;
    switch (result) {
    case 1: sprite = 19781; break;
    case 4: sprite = 19801; break;
    case 2: sprite = 19780; break;
    case 5: sprite = 19800; break;
    case 6: sprite = byte_at(kSpriteVariant) != 0 ? 19797 : 19799; break;
    case 7: sprite = byte_at(kSpriteVariant) != 0 ? 19796 : 19798; break;
    case 3: sprite = 19782; break;
    default: return;
    }
    draw_unit(sprite, result_x, y, kRowDepth);
}

// hud_session_team_record (0C082F28): the screen (see the top of the file). Returns 0.
uint32_t session_team_record(uint32_t record, ContextPointer context) {
    SavedMacl macl;
    // r8..r13, fr12..fr15, pr, MACL and 28 bytes of locals.
    constexpr uint32_t kFrameBytes = 76;
    GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    int32_t pad = byte_at(load<uint32_t>(ctx + kPadObject) + 10);
    const int32_t code = team_code(record, cursor_team(record));
    if (byte_at(load<uint32_t>(kSessionRecordPointer) + 2) > 1) pad = 2;
    call_game(kSideControllerClass, pad);
    update_repeat_counter(ctx, pad);

    // The team, the column titles and the bar.
    draw_unit(19778, 176.0f, 40.0f, kDepth);
    draw_unit(static_cast<uint32_t>(static_cast<int32_t>(
                  load<int16_t>(kTeamCrestAssets + 8 * static_cast<uint32_t>(code)))),
              48.0f, 104.0f, kDepth);
    draw_unit(asset_at(kTeamTitleAssets, code), 40.0f, 136.0f, kDepth);
    draw_unit(19807, 467.0f, 112.0f, kDepth);
    draw_unit(19746, 544.0f, 112.0f, kDepth);
    draw_unit(19753, 268.0f, 112.0f, kDepth);
    draw_unit(19744, 400.0f, 112.0f, kDepth);
    draw_unit(19739, 327.0f, 112.0f, kDepth);
    draw_alpha(19767, 32.0f, 160.0f, 72.0f, kOne, kDepth, kOne);
    draw_alpha(19760, 480.0f, 416.0f, kOne, kOne, kDepth, kOne);
    draw_alpha(19764, 504.0f, 416.0f, kOne, kOne, kDepth, kOne);

    // The 3 x 7 grid: slots from the team count - 1 on are shaded.
    constexpr float kShade = 0.5f;
    for (int32_t line = 0; line < 7; ++line) {
        int32_t slot = line * kRowsPerLine;
        const float y = static_cast<float>(line * 32 + 192);
        int32_t column_x = 32;
        for (int32_t column = 0; column < kRowsPerLine; ++column) {
            if (slot >= byte_at(record + kTeams) - 1) {
                const float x = static_cast<float>(column_x);
                draw_alpha(19758, x, y, kOne, kOne, kSlotDepth, kShade);
                draw_alpha(17856, x, y, 24.0f, 3.0f, kSlotBarDepth, kShade);
            }
            column_x += 192;
            ++slot;
        }
    }

    // The totals over the played cells. The original also sums points (3, 2 and 1 for results 1, 6 and 4, 1 for 3)
    // and never uses them.
    int32_t goals_for = 0, goals_against = 0, won = 0, drawn = 0, lost = 0;
    for (int32_t opponent = 0; opponent < byte_at(record + kTeams); ++opponent) {
        if (cursor_team(record) == opponent) continue;
        switch (byte_at(cell_address(record, cursor_team(record), opponent) + kResult)) {
        case 1:
        case 6:
        case 4: ++won; break;
        case 2:
        case 7:
        case 5: ++lost; break;
        case 3: ++drawn; break;
        default: break;
        }
        const uint32_t cell = cell_address(record, cursor_team(record), opponent);
        goals_against += load<uint8_t>(cell + kGoalsAgainst);
        goals_for += load<uint8_t>(cell + kGoalsFor);
    }
    call_game(kDrawNumber, goals_for, 496.0f, 136.0f, kDepth);
    call_game(kDrawNumber, goals_against, 560.0f, 136.0f, kDepth);
    call_game(kDrawNumber, won, 288.0f, 136.0f, kDepth);
    call_game(kDrawNumber, lost, 416.0f, 136.0f, kDepth);
    call_game(kDrawNumber, drawn, 352.0f, 136.0f, kDepth);

    // The opponents' rows of the page.
    int32_t listed = 0;
    for (int32_t opponent = 0; opponent < byte_at(record + kTeams); ++opponent) {
        if (cursor_team(record) == opponent) continue;
        if (listed - kRowsPerLine * byte_at(record + kScroll) >= 0) {
            const int32_t row = listed - kRowsPerLine * byte_at(record + kScroll);
            const uint32_t cell = cell_address(record, cursor_team(record), opponent);
            const int32_t opponent_code = team_code(record, opponent);
            const PushedWords result{static_cast<uint32_t>(byte_at(cell + kResult))};
            call_game(kDrawOpponentRow, row, opponent_code, static_cast<uint32_t>(load<uint8_t>(cell + kGoalsFor)),
                      static_cast<uint32_t>(load<uint8_t>(cell + kGoalsAgainst)));
        }
        ++listed;
        if (listed - kRowsPerLine * byte_at(record + kScroll) >= kRowsPerPage) opponent = byte_at(record + kTeams);
    }

    // Closing: count 20 frames, then back to the table (state 0).
    if (byte_at(record + kFrames) != 0) {
        store<uint8_t>(record + kFrames, static_cast<uint8_t>(byte_at(record + kFrames) + 1));
        if (byte_at(record + kFrames) >= 20) {
            store<uint8_t>(record + kState, 0);
            store<uint8_t>(record + kFrames, 0);
        }
        return 0;
    }
    // The scroll arrows, blinking, and the pad.
    if (byte_at(record + kScroll) > 0) {
        draw_alpha(19777, 32.0f, 176.0f, kOne, kOne, kDepth, pulse_alpha(ctx));
        if (direction(ctx, pad_mask(pad, 0x10))) {
            store<uint8_t>(record + kScroll, static_cast<uint8_t>(byte_at(record + kScroll) - 1));
            play(kScrollEffect);
        }
    }
    if (kRowsPerLine * byte_at(record + kScroll) < byte_at(record + kTeams) - kRowsPerPage) {
        draw_alpha(19774, 32.0f, 408.0f, kOne, kOne, kDepth, pulse_alpha(ctx));
        if (direction(ctx, pad_mask(pad, 0x20))) {
            store<uint8_t>(record + kScroll, static_cast<uint8_t>(byte_at(record + kScroll) + 1));
            play(kScrollEffect);
        }
    }
    if (call_game<int32_t>(kButton4Free, pad) != 0) {
        store<uint8_t>(record + kState, 1);
        play(286);
        play(285);
        store<uint8_t>(record + kFrames, 1);
    }
    return 0;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C082F28, hud_session_team_record, game::hud::session_team_record)
VS2_GAME_FUNCTION(0x0C0841D4, hud_draw_number_3_digits, game::hud::draw_number_3_digits)
VS2_GAME_FUNCTION(0x0C0842B2, hud_draw_number_2_digits, game::hud::draw_number_2_digits)
VS2_GAME_FUNCTION(0x0C084358, hud_draw_opponent_row, game::hud::draw_opponent_row)
