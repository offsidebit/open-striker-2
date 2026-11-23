// The team table screen: one row per team, drawn column by column. The row of
// team `team` is a 12-byte record of the table at 0C2DBD1C (three name
// characters, then byte fields); each column has a drawer taking (x, y, team),
// listed in two tables of six function pointers - 0C140CC4 for the drawers
// that place their sprites with sprite_layer_alloc, 0C140CDC for the copies
// that use the second sprite entry point (sprite_layer_free_at_position). What the byte fields
// count has not been established, so they are named by offset.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "libc/runtime.h"
#include "match/match_record.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

// The two sprite entry points, both (layer, x, y, frame).
constexpr uint32_t kSpriteAlloc = 0x0C122798;     // sprite_layer_alloc
constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)

// Text helpers of gfx/text_sprites.cpp, one per entry point.
constexpr uint32_t kPutDigit = 0x0C0CCCE6, kPutDigitB = 0x0C0CCD0C;      // text_put_digit(x, y, digit)
constexpr uint32_t kPutNumber = 0x0C0CCEC8, kPutNumberB = 0x0C0CCF8E;    // text_put_number(x, y, value, style)
constexpr uint32_t kPutCharB = 0x0C0CCB08;                                // text_clear_char(x, y, text)

// Sprite layers of a cell: its frame (2), the frame's shadow (3) and the
// content (1).
constexpr uint32_t kFrameLayer = 2, kShadowLayer = 3, kContentLayer = 1;

// Word added to the y coordinate of every HUD row (read through its getter
// gd_status_second_word_get in the original, a plain load).
constexpr uint32_t kScreenOriginY = 0x0C362308;
// Sprite layout table: 6 bytes per frame, +4 width - 1, +5 height - 1.
constexpr uint32_t kLayoutEntryBytes = 6;

// One team's row of the table.
class TeamRow : public GuestRecord {
public:
    static constexpr uint32_t kTable = 0x0C2DBD1C;
    static constexpr uint32_t kBytes = 12;
    explicit TeamRow(uint32_t team) : GuestRecord(kTable + kBytes * team) {}
    uint32_t name() const { return at(0x00); }                         // s8[3]; a 0 ends it early
    uint32_t byte_4() const { return at(0x04); }                       // shown as a number
    uint32_t byte_5() const { return at(0x05); }                       // shown as digits; subtracted from +4
    uint32_t icon_index() const { return at(0x06); }                   // u8 into the s16 frames at 0C140C64
    uint32_t label_index() const { return at(0x07); }                  // u8 into the s16 frames at 0C1931A4
    uint32_t bar() const { return at(0x08); }                          // s8: 0..9, else nothing is drawn
};

// The column drawers' cell frames.
constexpr uint32_t kFrameDigits = 20361, kShadowDigits = 20387;
constexpr uint32_t kFrameNumbers = 20359, kShadowNumbers = 20384;
constexpr uint32_t kFrameIcon = 20360, kShadowIcon = 20386;
constexpr uint32_t kFrameLabel = 20362, kShadowLabel = 20388;

uint32_t sign_extended(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }
uint32_t sign_extended_16(int16_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

// The digits of +5: two from 10 up - the tens at x + 257 (one column right
// of x in the byte-wide x of text_put_digit), the units at x + 4 - else one
// at x + 3, all one row down. The original re-reads the byte for each use;
// the single digit is read sign-extended. The last digit is a tail call.
void draw_digit_cell(uint32_t place, uint32_t putDigit, uint32_t x, uint32_t y, uint32_t team) {
    constexpr int32_t kBase = 10;
    constexpr uint32_t kTensX = 257, kUnitsX = 4, kSingleX = 3;
    const uint32_t value = TeamRow(team).byte_5();
    uint32_t lastX, lastDigit;
    {
        GuestFrame frame(28);    // five saved registers, pr and a local
        call_game(place, kFrameLayer, x, y, kFrameDigits);
        call_game(place, kShadowLayer, x, y, kShadowDigits);
        if (static_cast<int32_t>(load<uint8_t>(value)) >= kBase) {
            const int32_t tens = game_div(load<uint8_t>(value), kBase);
            call_game(putDigit, x + kTensX, y + 1, static_cast<uint32_t>(tens));
            lastX = x + kUnitsX;
            lastDigit = static_cast<uint32_t>(game_mod(load<uint8_t>(value), kBase));
        } else {
            lastX = x + kSingleX;
            lastDigit = sign_extended(load<int8_t>(value));
        }
    }
    tail_call_game(putDigit, lastX, y + 1, lastDigit);
}

// +4 as a number (style 1) two columns right and one row down, then +4 - +5
// (style 0) five columns further (a tail call).
void draw_number_cell(uint32_t place, uint32_t putNumber, uint32_t x, uint32_t y, uint32_t team) {
    constexpr uint32_t kFirstX = 2, kSecondX = 7;
    const TeamRow row(team);
    {
        GuestFrame frame(16);    // three saved registers and pr
        call_game(place, kFrameLayer, x, y, kFrameNumbers);
        call_game(place, kShadowLayer, x, y, kShadowNumbers);
        call_game(putNumber, x + kFirstX, y + 1, sign_extended(load<int8_t>(row.byte_4())), 1u);
    }
    const uint32_t difference = sign_extended(load<int8_t>(row.byte_4())) - sign_extended(load<int8_t>(row.byte_5()));
    tail_call_game(putNumber, x + kSecondX, y + 1, difference, 0u);
}

// The icon of +6 (frames 0C140C64) in the cell.
void draw_icon_cell(uint32_t place, uint32_t x, uint32_t y, uint32_t team) {
    constexpr uint32_t kIconFrames = 0x0C140C64;
    GuestFrame frame(20);    // three saved registers, pr and the team
    call_game(place, kFrameLayer, x, y, kFrameIcon);
    call_game(place, kShadowLayer, x, y, kShadowIcon);
    const uint32_t icon = load<uint8_t>(TeamRow(team).icon_index());
    call_game(place, kContentLayer, x, y, sign_extended_16(load<int16_t>(kIconFrames + 2 * icon)));
}

// The bar of +8 (frames 0C140CB0, at most the tenth) on the content layer at
// the cell's position (bytes) when it is 0..9. The original jumps, with its
// frame popped, into a helper that clamps the value to 9 and tail-calls
// sprite_layer_alloc; that helper is no function of its own in the
// recompiled game, so it is written out here. Both copies of the column use
// sprite_layer_alloc.
void draw_bar_cell(uint32_t x, uint32_t y, uint32_t team) {
    constexpr uint32_t kBarFrames = 0x0C140CB0;
    constexpr int32_t kLastBar = 9;
    const int8_t bar = load<int8_t>(TeamRow(team).bar());
    if (bar < 0 || bar > kLastBar) return;
    uint32_t index = static_cast<uint32_t>(bar) & 0x0F;
    if (static_cast<int32_t>(index & 0xFF) > kLastBar) index = kLastBar;
    tail_call_game(kSpriteAlloc, kContentLayer, x & 0xFF, y & 0xFF,
                   sign_extended_16(load<int16_t>(kBarFrames + 2 * (index & 0xFF))));
}

}  // namespace

// hud_table_draw_digits / hud_table_clear_digits_column: the digits column.
void draw_digit_column(uint32_t x, uint32_t y, uint32_t team) { draw_digit_cell(kSpriteAlloc, kPutDigit, x, y, team); }
void draw_digit_column_b(uint32_t x, uint32_t y, uint32_t team) {
    draw_digit_cell(kFreeSpritesAt, kPutDigitB, x, y, team);
}

// hud_table_draw_numbers / hud_table_clear_numbers_column: the two-number column.
void draw_number_column(uint32_t x, uint32_t y, uint32_t team) {
    draw_number_cell(kSpriteAlloc, kPutNumber, x, y, team);
}
void draw_number_column_b(uint32_t x, uint32_t y, uint32_t team) {
    draw_number_cell(kFreeSpritesAt, kPutNumberB, x, y, team);
}

// hud_table_draw_icon / hud_table_clear_icon_column: the icon column.
void draw_icon_column(uint32_t x, uint32_t y, uint32_t team) { draw_icon_cell(kSpriteAlloc, x, y, team); }
void draw_icon_column_b(uint32_t x, uint32_t y, uint32_t team) { draw_icon_cell(kFreeSpritesAt, x, y, team); }

// hud_table_draw_bar / hud_table_clear_bar_column: the bar column (identical copies).
void draw_bar_column(uint32_t x, uint32_t y, uint32_t team) { draw_bar_cell(x, y, team); }
void draw_bar_column_b(uint32_t x, uint32_t y, uint32_t team) { draw_bar_cell(x, y, team); }

// hud_table_clear_label_column: the label column (second entry point): the label of +7
// (frames 0C1931A4) one column right of x, then the team's name, a
// character at a time from two columns past the label (layout width of
// frame 4038), each advanced by the width of frame 3941. The characters go
// through a two-byte string on the stack, as text_clear_char takes a text
// address.
void draw_label_column_b(uint32_t x, uint32_t y, uint32_t team) {
    constexpr uint32_t kLabelFrames = 0x0C1931A4;
    constexpr uint32_t kLabelLayer = 5, kBackLayer = 0;
    constexpr uint32_t kLabelWidth = kSpriteLayouts + 24232;       // u8: width of the label (frame 4038, +4)
    constexpr uint32_t kCharLayout = kSpriteLayouts + 23646;       // layout entry of frame 3941
    constexpr uint32_t kNameLength = 3, kNameGap = 2;
    constexpr uint32_t kTextLocal = 12;

    // Six saved registers, pr and 16 bytes of locals (the string at +12).
    GuestFrame frame(44);
    const TeamRow row(team);
    call_game(kFreeSpritesAt, kBackLayer, x, y, kFrameLabel);
    call_game(kFreeSpritesAt, kShadowLayer, x, y, kShadowLabel);
    const uint32_t label = load<uint8_t>(row.label_index());
    call_game(kFreeSpritesAt, kLabelLayer, x + 1, y, sign_extended_16(load<int16_t>(kLabelFrames + 2 * label)));

    uint32_t charX = x + 1 + load<uint8_t>(kLabelWidth) + kNameGap;
    const uint32_t text = frame[kTextLocal];
    for (uint32_t i = 0; i < kNameLength; ++i) {
        store<int8_t>(text, load<int8_t>(row.name() + i));
        store<int8_t>(text + 1, 0);
        if (load<int8_t>(text) == 0) break;
        call_game(kPutCharB, charX, y, text);
        charX += LayoutEntry(kCharLayout).width();
    }
}

// hud_table_draw_row: draws the row of `team` at the y of its table entry
// (0C140CA6): the six column drawers at the x of the table 0C140CA0, from
// the table of the first entry point when `first` is set, else the second.
void draw_team_row(uint32_t team, uint32_t first) {
    constexpr uint32_t kColumnX = 0x0C140CA0;                 // u8[6]
    constexpr uint32_t kRowY = 0x0C140CA6;                    // u8 per team
    constexpr uint32_t kDrawers = 0x0C140CC4, kDrawersB = 0x0C140CDC;
    constexpr uint32_t kColumns = 6;
    GuestFrame frame(24);    // five saved registers and pr
    const uint32_t drawers = first != 0 ? kDrawers : kDrawersB;
    for (uint32_t i = 0; i < kColumns; ++i) {
        call_game(load<uint32_t>(drawers + 4 * i), static_cast<uint32_t>(load<uint8_t>(kColumnX + i)),
                  static_cast<uint32_t>(load<uint8_t>(kRowY + team)), team);
    }
}

// hud_table_draw_heading: the table's heading - the frame 20355 at (27, 4) and six
// column titles (frames 0C140C44) on row 10 at the x of 0C140C9A - placed
// with the first entry point when `first` is set, else the second.
void draw_table_heading(uint32_t first) {
    constexpr uint32_t kTitleFrames = 0x0C140C44;             // s16[6]
    constexpr uint32_t kTitleX = 0x0C140C9A;                  // u8[6]
    constexpr uint32_t kHeading = 20355, kHeadingX = 27, kHeadingY = 4, kTitleY = 10;
    constexpr uint32_t kTitles = 6, kHeadingLayer = 0;
    GuestFrame frame(24);    // five saved registers and pr
    const uint32_t place = first != 0 ? kSpriteAlloc : kFreeSpritesAt;
    call_game(place, kHeadingLayer, kHeadingX, kHeadingY, kHeading);
    for (uint32_t i = 0; i < kTitles; ++i) {
        call_game(place, kHeadingLayer, static_cast<uint32_t>(load<uint8_t>(kTitleX + i)), kTitleY,
                  sign_extended_16(load<int16_t>(kTitleFrames + 2 * i)));
    }
}

// hud_table_draw_corners: the table's two corner labels, outside match phase 6: in
// `mode` 1 only the right label (frame 18355 at x 6), in mode 0 only the
// left pair (frames 18354 and 18356, right-aligned at x 76 by the layout
// widths of frames 1970 and 1972), otherwise all three; each sits its
// layout height above row 57 of the screen.
void draw_table_corners(ContextPointer context, uint32_t modeArgument) {
    constexpr int16_t kPhaseHidden = 6;
    constexpr uint32_t kRowY = 57, kRightEdge = 76, kRightX = 6;
    constexpr uint32_t kLeftA = 18354, kLeftB = 18356, kRight = 18355;
    constexpr uint32_t kLayoutA = kSpriteLayouts + 1970 * kLayoutEntryBytes;   // +11820
    constexpr uint32_t kLayoutB = kSpriteLayouts + 1972 * kLayoutEntryBytes;   // +11832
    constexpr uint32_t kRightLayout = 0x0C1A58CA;                       // layout entry of frame 18355 (+5 height)
    constexpr uint32_t kCornerLayer = 0;
    GuestFrame frame(28);    // five saved registers, pr and a local
    if (HudMatchState(match::MatchContext(context).match_state()).phase() == kPhaseHidden) return;
    const uint32_t y = load<uint32_t>(kScreenOriginY) + kRowY;
    const uint32_t mode = modeArgument & 0xFF;
    if (mode != 1) {
        call_game(kSpriteAlloc, kCornerLayer,
                  -static_cast<uint32_t>(LayoutEntry(kLayoutA).width()) - LayoutEntry(kLayoutB).width() + kRightEdge,
                  y - LayoutEntry(kLayoutA).height(), kLeftA);
        call_game(kSpriteAlloc, kCornerLayer, -static_cast<uint32_t>(LayoutEntry(kLayoutB).width()) + kRightEdge,
                  y - LayoutEntry(kLayoutA).height(), kLeftB);
    }
    if (mode != 0) call_game(kSpriteAlloc, kCornerLayer, kRightX, y - LayoutEntry(kRightLayout).height(), kRight);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CCD54, hud_table_draw_digits, game::hud::draw_digit_column)
VS2_GAME_FUNCTION(0x0C0CCE00, hud_table_clear_digits_column, game::hud::draw_digit_column_b)
VS2_GAME_FUNCTION(0x0C0CD06C, hud_table_draw_numbers, game::hud::draw_number_column)
VS2_GAME_FUNCTION(0x0C0CD0CA, hud_table_clear_numbers_column, game::hud::draw_number_column_b)
VS2_GAME_FUNCTION(0x0C0CD128, hud_table_draw_icon, game::hud::draw_icon_column)
VS2_GAME_FUNCTION(0x0C0CD178, hud_table_clear_icon_column, game::hud::draw_icon_column_b)
VS2_GAME_FUNCTION(0x0C0CD1E4, hud_table_draw_bar, game::hud::draw_bar_column)
VS2_GAME_FUNCTION(0x0C0CD21A, hud_table_clear_bar_column, game::hud::draw_bar_column_b)
VS2_GAME_FUNCTION(0x0C0CCC38, hud_table_clear_label_column, game::hud::draw_label_column_b)
VS2_GAME_FUNCTION(0x0C0CC98C, hud_table_draw_row, game::hud::draw_team_row)
VS2_GAME_FUNCTION(0x0C0CC90E, hud_table_draw_heading, game::hud::draw_table_heading)
VS2_GAME_FUNCTION(0x0C0CC788, hud_table_draw_corners, game::hud::draw_table_corners)
