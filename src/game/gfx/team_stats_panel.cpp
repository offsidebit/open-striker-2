// The team statistics panel: one row of the team statistics table (80 bytes, a 40-byte entry per side) drawn with
// sprites on layer 5 below a title sprite.
//
// Every position in it comes from the sprite layout table at 0C1A2A98: 6 bytes per sprite frame (the frame number
// without its 0x4000 bit), +4 the width and +5 the height in screen units. The panel is, from the top:
//   * a first line with each side's +0 count (two digits) and a label sprite for the side (the text code the caller
//     passes, or code 38/39 for the side the match record's +0x23 byte designates while the match state's +8
//     halfword is set);
//   * unless the match mode (state +0x10) is 20, or 27 or 14 with state +8 set, a list of up to nine lines: line i
//     shows, for each side whose count is above i, a mark sprite and that side's i-th 16-bit value (+20);
//   * a divider bar of three sprites, the middle one stretched 21 times;
//   * four label sprites stacked on the left and, beside them, both sides' +2 (at most 99), +3, +4 and +5 bytes,
//     the last line followed by sprite 18597 on each side.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kSpriteAlloc = 0x0C122798;        // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kPlaceTextSprite = 0x0C0EB5E0;    // hud_place_text_sprite(x, y, code, layer)
constexpr uint32_t kDrawCappedCount = 0x0C0EBE7A;    // hud_draw_capped_count(x, y, value, b): two digits
constexpr uint32_t kDrawShortValue = 0x0C0EBEE4;     // hud_draw_short_value(x, y, value, b): three digits

constexpr uint32_t kLayout = 0x0C1A2A98;             // 6 bytes per sprite frame: +4 width, +5 height
constexpr uint32_t kLayoutBytes = 6;
constexpr uint32_t kFrameNumberMask = 0xFFFFBFFF;    // a sprite id without its 0x4000 bit is its layout index
constexpr uint32_t kTextSprites = 0x0C19959C;        // u32 sprite id per text code
constexpr uint32_t kTeamStats = 0x0C2E65BC;          // rows of 80 bytes, 40 per side
constexpr uint32_t kTeamStatsRowBytes = 80, kSideBytes = 40;

constexpr uint32_t kAltCodeFlag = 0x0C2855CC;        // word: 0 picks code 38, else 39
constexpr uint32_t kAltCodeOff = 38, kAltCodeOn = 39;

constexpr uint32_t kPanelLayer = 5;
constexpr uint32_t kTitleLayer = 0;
constexpr uint32_t kTitleFrame = 19320;
constexpr uint32_t kTitleSpacerFrame = 19449;        // only its height is used: the title's y is it plus 4
constexpr uint32_t kHeaderFrame = 18572;
constexpr uint32_t kCountDigitFrame = 18576;         // the digits hud_draw_capped_count draws
constexpr uint32_t kValueDigitFrame = 18586;         // the digits hud_draw_short_value draws
constexpr uint32_t kListMarkFrame = 18599;
constexpr uint32_t kBarLeftFrame = 18573, kBarMiddleFrame = 18574, kBarRightFrame = 18575;
constexpr uint32_t kFigureLabelFrames[] = {18600, 18529, 18570, 18528};
constexpr uint32_t kFigureSuffixFrame = 18597;

constexpr int32_t kShiftedMode = 2;                  // the caller's mode that moves the panel right
constexpr uint32_t kShiftedModeOffset = 32;
constexpr uint32_t kTitleLeftX = 1, kTitleRightEdge = 79, kTitleGap = 4;
constexpr int32_t kListLines = 9;
constexpr int32_t kMaxFigure = 99;
constexpr float kBarStretch = 21.0f;
constexpr int32_t kDecimal = 10;

// Match modes (state +0x10) without the value list; 27 and 14 only while state +8 is set.
constexpr int32_t kModeNoList = 20, kModeNoListA = 27, kModeNoListB = 14;

constexpr uint32_t kFrameBytes = 96;                 // six saved registers, pr and 68 bytes of locals

hud::LayoutEntry layout(uint32_t frame) {
    return hud::LayoutEntry(kLayout + kLayoutBytes * (frame & kFrameNumberMask));
}
int32_t width(uint32_t frame) { return static_cast<int32_t>(layout(frame).width()); }
int32_t height(uint32_t frame) { return static_cast<int32_t>(layout(frame).height()); }

uint32_t signed_byte(uint32_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }

// One side's 40-byte entry of a team statistics row.
class SideStats : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t count() const { return load<uint8_t>(at(0)); }          // shown on the first line; length of the list
    int32_t count_signed() const { return load<int8_t>(at(0)); }
    uint32_t figure(uint32_t offset) const { return load<uint8_t>(at(offset)); }   // the bytes +2 .. +5
    int32_t value(int32_t index) const { return load<int16_t>(at(20 + 2 * static_cast<uint32_t>(index))); }
};
constexpr uint32_t kFigureA = 2, kFigureB = 3, kFigureC = 4, kFigureD = 5;

hud::HudMatchState match_state(ContextPointer context) {
    return hud::HudMatchState(match::MatchContext(context).match_state());
}

// The label of `side` on the first line: the caller's code, or 38/39 for the side the match record designates.
uint32_t side_label(ContextPointer context, uint32_t code, uint32_t side) {
    if (match_state(context).setting_state() != 0 && match::MatchRecord(context).active_slot() == side) {
        return load<uint32_t>(kAltCodeFlag) == 0 ? kAltCodeOff : kAltCodeOn;
    }
    return code;
}

}  // namespace

// hud_draw_team_stats_panel: draws the panel for row `row` of the team statistics table at (x, y), the two stack arguments,
// moved 32 units right in mode 2. `firstCode` / `secondCode` are the text codes labelling the two sides. The
// title sprite is placed at the left edge, or ending at column 79 when the match record's current slot is not 0.
void draw_team_stats_panel(ContextPointer context, uint32_t row, uint32_t firstCode, uint32_t secondCode,
                           int32_t mode) {
    uint32_t x = stack_argument(0);
    const uint32_t y = stack_argument(1);
    GuestFrame frame(kFrameBytes);
    if (mode == kShiftedMode) x += kShiftedModeOffset;

    const uint32_t titleY = static_cast<uint32_t>(height(kTitleSpacerFrame)) + kTitleGap;
    const uint32_t titleX = match::MatchRecord(context).current_slot() != 0
                                ? kTitleRightEdge - static_cast<uint32_t>(width(kTitleFrame))
                                : kTitleLeftX;
    call_game(kFreeSpritesAt, kTitleLayer, titleX, titleY, kTitleFrame);

    int32_t lineY = 0;   // offset of the current line below y
    call_game(kSpriteAlloc, kPanelLayer, x - 1, y, kHeaderFrame);

    const uint32_t stats = kTeamStats + row * kTeamStatsRowBytes;
    const SideStats sides[2] = {SideStats(stats), SideStats(stats + kSideBytes)};

    // First line, left side: the count right-aligned before x, its label further left (one digit width more for
    // every digit after the first).
    const uint32_t firstLabel = side_label(context, firstCode, 0);
    const uint32_t firstCount = sides[0].count();
    int32_t offset = -width(kCountDigitFrame) - 1;
    call_game(kDrawCappedCount, x + offset, y, firstCount, kPanelLayer);
    for (int32_t rest = game_div(static_cast<int32_t>(firstCount), kDecimal); rest != 0;
         rest = game_div(rest, kDecimal)) {
        offset -= width(kCountDigitFrame);
    }
    const uint32_t labelSprite = load<uint32_t>(kTextSprites + 4 * firstLabel);
    offset -= width(labelSprite) + 1;
    call_game(kPlaceTextSprite, x + offset, y, firstLabel, kPanelLayer);

    // Right side: the count from x + 2, moved right per extra digit, its label one digit width after it.
    const uint32_t secondCount = sides[1].count();
    const uint32_t secondLabel = side_label(context, secondCode, 1);
    offset = 2;
    for (int32_t rest = game_div(static_cast<int32_t>(secondCount), kDecimal); rest != 0;
         rest = game_div(rest, kDecimal)) {
        offset += width(kCountDigitFrame);
    }
    call_game(kDrawCappedCount, x + offset, y, static_cast<uint32_t>(sides[1].count_signed()), kPanelLayer);
    offset += width(kCountDigitFrame);
    call_game(kPlaceTextSprite, x + offset, signed_byte(y), secondLabel, kPanelLayer);

    // The value list: left column before x, right column three value digits after it.
    const hud::HudMatchState state = match_state(context);
    const int32_t matchMode = state.substate();
    const bool hideList = matchMode == kModeNoList ||
                          (state.setting_state() != 0 && (matchMode == kModeNoListA || matchMode == kModeNoListB));
    if (hideList) {
        lineY += height(kListMarkFrame);
    } else {
        const int32_t columns[2] = {-width(kListMarkFrame) - 1, 3 * width(kValueDigitFrame) + 3};
        lineY += height(kHeaderFrame) + 2;
        for (int32_t line = 0; line < kListLines; ++line) {
            const uint32_t lineTop = y + lineY;
            bool listed = false;
            for (int32_t side = 0; side < 2; ++side) {
                if (static_cast<int32_t>(sides[side].count()) <= line) continue;
                listed = true;
                call_game(kSpriteAlloc, kPanelLayer, x + columns[side], lineTop, kListMarkFrame);
                const int32_t valueX = columns[side] - width(kValueDigitFrame) - 1;
                call_game(kDrawShortValue, x + valueX, signed_byte(lineTop),
                          static_cast<uint32_t>(sides[side].value(line)), kPanelLayer);
            }
            if (listed) lineY += height(kListMarkFrame);
        }
    }
    lineY += 1;

    // Divider bar: the middle sprite is stretched 21 times and the right end placed after it.
    const uint32_t barTop = y + lineY;
    int32_t barX = -11;
    call_game(kSpriteAlloc, kPanelLayer, x + barX, barTop, kBarLeftFrame);
    barX += width(kBarLeftFrame);
    const hud::PlacedSprite middle(call_game<uint32_t>(kSpriteAlloc, kPanelLayer, x + barX, barTop, kBarMiddleFrame));
    if (middle.address() != 0) middle.set_scale_x(middle.scale_x() * kBarStretch);
    barX = static_cast<int32_t>(
        op_ftrc(static_cast<float>(barX) + static_cast<float>(width(kBarMiddleFrame)) * kBarStretch));
    call_game(kSpriteAlloc, kPanelLayer, x + barX, barTop, kBarRightFrame);

    // The four figure labels, stacked at x - 2.
    lineY += height(kBarLeftFrame);
    const uint32_t labelX = x - 2;
    const uint32_t labelTop = y + lineY;
    call_game(kSpriteAlloc, kPanelLayer, labelX, labelTop, kFigureLabelFrames[0]);
    call_game(kSpriteAlloc, kPanelLayer, labelX, labelTop + height(kFigureLabelFrames[0]), kFigureLabelFrames[1]);
    call_game(kSpriteAlloc, kPanelLayer, labelX, labelTop + 2 * height(kFigureLabelFrames[0]),
              kFigureLabelFrames[2]);
    call_game(kSpriteAlloc, kPanelLayer, labelX, labelTop + 3 * height(kFigureLabelFrames[0]),
              kFigureLabelFrames[3]);

    // The figures, one line per byte; the left side gets the full y, the right side its low byte, sign-extended.
    lineY += 1;
    const int32_t columns[2] = {-height(kFigureSuffixFrame) - width(kValueDigitFrame) - 4,
                                width(kValueDigitFrame) + 5};
    const uint32_t firstTop = y + lineY;
    for (int32_t side = 0; side < 2; ++side) {
        uint32_t figure = sides[side].figure(kFigureA);
        if (static_cast<int32_t>(figure) > kMaxFigure) figure = kMaxFigure;
        call_game(kDrawShortValue, x + columns[side], signed_byte(firstTop), figure, kPanelLayer);
    }
    for (const uint32_t field : {kFigureB, kFigureC}) {
        lineY += height(kValueDigitFrame) + 1;
        call_game(kDrawShortValue, x + columns[0], y + lineY, sides[0].figure(field), kPanelLayer);
        call_game(kDrawShortValue, x + columns[1], signed_byte(y + lineY), sides[1].figure(field), kPanelLayer);
    }
    lineY += height(kValueDigitFrame) + 1;
    const uint32_t lastTop = y + lineY;
    call_game(kDrawShortValue, x + columns[0], lastTop, sides[0].figure(kFigureD), kPanelLayer);
    call_game(kSpriteAlloc, kPanelLayer, x + (columns[0] + width(kValueDigitFrame)), lastTop, kFigureSuffixFrame);
    call_game(kDrawShortValue, x + columns[1], signed_byte(lastTop), sides[1].figure(kFigureD), kPanelLayer);
    call_game(kSpriteAlloc, kPanelLayer, x + (columns[1] + width(kValueDigitFrame)), lastTop, kFigureSuffixFrame);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0EB610, hud_draw_team_stats_panel, game::gfx::draw_team_stats_panel)
