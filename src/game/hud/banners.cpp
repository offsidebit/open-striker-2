// Small HUD placement helpers: centring a layout entry on the 80-unit-wide
// banner row, clearing the banner and meter rectangles off the sprite layers,
// and the score-row sprite.
//
// Layout entries (6 bytes, see power_gauge.cpp) hold width - 1 at +4 and
// height - 1 at +5; the code here uses the raw bytes as the original does.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "abi.h"
#include "cheats.h"
#include "guest.h"
#include "hud/records.h"
#include "libc/runtime.h"
#include "match/match_record.h"
#include "gfx/sprite_layout.h"

namespace vs2::game {
std::atomic<int> g_cheatGoalsPending{0};
std::atomic<int> g_cheatClockPending{0};
}  // namespace vs2::game

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteLayerHideRect = 0x0C122D4E;    // (layer, x0, y0, x1, [stack] y1)
constexpr uint32_t kSpriteLayerSetOffset = 0x0C122DDE;   // sprite_layer_set_offset(layer, x, y)
constexpr uint32_t kScreenWord04 = 0x0C122514;           // gd_status_first_word_get()
constexpr uint32_t kScreenOriginY = 0x0C12251A;          // gd_status_second_word_get()
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;         // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kSpriteAlloc = 0x0C122798;            // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kClearLayerFlags = 0x0C122C3C;        // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;        // hud_draw_banner_frame()
constexpr uint32_t kDrawBannerBox = 0x0C0E9E3C;          // hud_draw_banner_box()
constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;  // hud_draw_number_row(a, value, digits, b, [stack] x, y, frame)

constexpr int32_t kRowWidth = 80;
constexpr int32_t kBannerHeight = 60;  // the banner area the messages are centred in vertically

// (kRowWidth - width) / 2, rounded toward zero as the original's addc/shar does.
int32_t centred(uint32_t width) {
    const int32_t margin = kRowWidth - static_cast<int32_t>(width);
    return (margin + (0 > margin ? 1 : 0)) >> 1;
}

// Integer addition wrapping at 32 bits, as the SH-4's add does.
int32_t wrapping_add(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
}

// (span - size) / 2, rounded toward zero: `size` centred in `span` units.
int32_t centred_on(int32_t span, uint32_t size) {
    const int32_t margin = span - static_cast<int32_t>(size);
    return (margin + (0 > margin ? 1 : 0)) >> 1;
}

// value / 2 rounded toward zero (addc/shar).
int32_t centred_half(uint32_t value) {
    const int32_t v = static_cast<int32_t>(value);
    return (v + (0 > v ? 1 : 0)) >> 1;
}

// Hides layer `layer`'s sprites inside (x0, y0)-(x1, y1); y1 goes on the stack.
void hide_rect(uint32_t layer, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
    GuestFrame push(4);
    store<uint32_t>(push[0], y1);
    call_game(kSpriteLayerHideRect, layer, x0, y0, x1);
}

}  // namespace

// hud_draw_banner_frame: clears the banner rectangle, centred on the row,
// from y = 4 down to its height + 4, and the same rectangle again moved down
// by the screen word at 0C362304 (read twice, as the original does).
void draw_banner_frame() {
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 4, kBottomMargin = 4;
    const uint32_t width = LayoutEntry(kBannerEntry).width();
    const uint32_t height = LayoutEntry(kBannerEntry).height();
    const uint32_t x0 = static_cast<uint32_t>(centred(width));
    const uint32_t x1 = x0 + width;
    // Saved r11..r13 and pr; the first y1 stays pushed during the second call.
    GuestFrame frame(16);
    GuestFrame firstPush(4);
    store<uint32_t>(firstPush[0], height + kBottomMargin);
    call_game(kSpriteLayerHideRect, 0u, x0, kTop, x1);
    const uint32_t bottom = height + kBottomMargin + call_game<uint32_t>(kScreenWord04);
    GuestFrame secondPush(4);
    store<uint32_t>(secondPush[0], bottom);
    const uint32_t top = call_game<uint32_t>(kScreenWord04) + kTop;
    call_game(kSpriteLayerHideRect, 0u, x0, top, x1);
}

// hud_draw_score_row: while bit 0x20 of the match state's +0x2C word is set, draws
// sprite 18760 centred on the row (in 8-unit layout steps) at
// 8 * origin-y + 412.
void draw_score_row(ContextPointer context) {
    constexpr uint32_t kEntry = 0x0C1A6248;
    constexpr uint32_t kShowScoreRow = 0x20;
    constexpr uint32_t kSprite = 18760;
    constexpr float kUnit = 8.0f, kBaseY = 412.0f;
    constexpr float kDepth = 0x1.0385C4p-9f;  // 0x3B01C2E2
    if ((HudMatchState(match::MatchContext(context).match_state()).display_flags() & kShowScoreRow) == 0) return;
    float y;
    {
        // Saved fr15 and pr.
        GuestFrame frame(8);
        y = kUnit * static_cast<float>(call_game<int32_t>(kScreenOriginY)) + kBaseY;
    }
    const float x = static_cast<float>(centred(LayoutEntry(kEntry).width())) * kUnit;
    tail_call_game(kDrawUnitSprite, kSprite, x, y, kDepth);
}

// hud_hide_meter_text: clears the meter text rectangle of `slot` (48 units per
// slot from x = 4, from 55 below the screen origin) on layer 0.
void hide_meter_text(uint32_t slot) {
    constexpr uint32_t kTextEntry = kSpriteLayouts + 17754, kExtraWidth = kSpriteLayouts + 17458;
    constexpr uint32_t kSlotWidth = 48, kSlotX = 4, kTop = 55;
    // Saved r13 and pr.
    GuestFrame frame(8);
    const uint32_t x0 = slot * kSlotWidth + kSlotX;
    const uint32_t y0 = call_game<uint32_t>(kScreenOriginY) + kTop;
    const uint32_t x1 = x0 + LayoutEntry(kTextEntry).width() + load<uint8_t>(kExtraWidth);
    hide_rect(0, x0, y0, x1, y0 + LayoutEntry(kTextEntry).height());
}

// hud_reset_layer_offsets: resets the offset of sprite layers 0..5.
void reset_layer_offsets() {
    constexpr int32_t kLayerCount = 6;
    // Saved r11..r13, fr15 and pr.
    GuestFrame frame(20);
    for (int32_t layer = 0; layer < kLayerCount; ++layer) call_game(kSpriteLayerSetOffset, layer, 0.0f, 0.0f);
}

// hud_hide_side_markers: clears the two marker rectangles of the side given by the
// signed byte `side` (nonzero: the right-hand ones) on layer 0.
void hide_side_markers(uint32_t sideArgument) {
    constexpr uint32_t kUpperEntry = 0x0C1A9C1A, kLowerEntry = 0x0C1A9C74;
    constexpr uint32_t kUpperY = 42, kLowerY = 47;
    const int32_t side = static_cast<int8_t>(sideArgument);
    // Saved pr and a local holding `side`.
    GuestFrame frame(8);
    store<int32_t>(frame[0], side);
    const uint32_t upperX = side != 0 ? 47 : 26;
    hide_rect(0, upperX, kUpperY, upperX + LayoutEntry(kUpperEntry).width(),
              LayoutEntry(kUpperEntry).height() + kUpperY);
    const uint32_t lowerX = side != 0 ? 46 : 25;
    hide_rect(0, lowerX, kLowerY, lowerX + LayoutEntry(kLowerEntry).width(),
              LayoutEntry(kLowerEntry).height() + kLowerY);
}

// hud_hide_second_side_markers: the same for the second pair of side markers (layout
// entries +28968, widened by the byte at +28966, and +29148).
void hide_side_markers_b(uint32_t sideArgument) {
    constexpr uint32_t kUpperEntry = kSpriteLayouts + 28968, kUpperExtraWidth = kSpriteLayouts + 28966;
    constexpr uint32_t kLowerEntry = kSpriteLayouts + 29148;
    constexpr uint32_t kUpperY = 42, kLowerY = 45;
    const int32_t side = static_cast<int8_t>(sideArgument);
    // Saved r13, pr and a local holding `side`.
    GuestFrame frame(12);
    store<int32_t>(frame[0], side);
    const uint32_t upperX = side != 0 ? 55 : 4;
    hide_rect(0, upperX, kUpperY, upperX + LayoutEntry(kUpperEntry).width() + load<uint8_t>(kUpperExtraWidth),
              LayoutEntry(kUpperEntry).height() + kUpperY);
    const uint32_t lowerX = side != 0 ? 60 : 9;
    hide_rect(0, lowerX, kLowerY, lowerX + LayoutEntry(kLowerEntry).width(),
              LayoutEntry(kLowerEntry).height() + kLowerY);
}

// hud_draw_sprite_row: draws the up to five sprites listed (s16, 0 = none) at
// `sprites`, left to right from `x` at height `y` with `alpha`: 12 units
// apart, 8 after the third.
void draw_sprite_row(uint32_t sprites, float x, float y, float alpha) {
    constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(asset, x, y, z, alpha)
    constexpr int32_t kCount = 5, kNarrowAfter = 2;
    constexpr float kSpacing = 12.0f, kNarrowSpacing = 8.0f;
    constexpr float kDepth = 0x1.04D550p-9f;  // 0x3B026AA8
    // Saved r10..r13, fr12..fr15, pr and 8 bytes of locals.
    GuestFrame frame(44);
    for (int32_t i = 0; i < kCount; ++i) {
        const uint32_t entry = sprites + 2 * static_cast<uint32_t>(i);
        if (load<int16_t>(entry) == 0) continue;
        call_game(kDrawSpriteScaled, static_cast<int32_t>(load<int16_t>(entry)), x, y, kDepth, alpha);
        x = x + (i == kNarrowAfter ? kNarrowSpacing : kSpacing);
    }
}

// hud_draw_side_scores: the two sides' counters (scores), blinking on a 64-frame
// cycle of the match state's +0x20 timer: drawn at the start of the cycle,
// the number rectangle of the side that scored (bottom row when the world's
// goal side is nonzero) cleared 34 frames in; at timer 10 that side's
// number is drawn again (a tail call).
void draw_side_scores(ContextPointer context) {
    constexpr uint32_t kDrawNumber = 0x0C0EAB2C;  // hud_draw_centred_number(value, x, y)
    constexpr uint32_t kNumberEntry = 0x0C1A7118;  // layout entry of a number
    constexpr uint32_t kNumberX = 40, kTopY = 22, kBottomY = 38;
    constexpr uint32_t kBlinkMask = 0x3F, kHideFrame = 34;
    constexpr int32_t kRedrawFrame = 10;
    const auto goal_side = [&] { return HudWorld(HudContext(context.address).world()).goal_side(); };
    const auto timer = [&] { return HudMatchState(match::MatchContext(context).match_state()).timer(); };
    uint32_t first, second;
    {
        // Saved r12, r13, pr and 12 bytes of locals.
        GuestFrame frame(24);
        const match::MatchRecord record(context);
        if (const int goals = g_cheatGoalsPending.exchange(0); goals > 0) {   // F9: the player scores
            const uint32_t counter = record.slot_at(0) + match::SlotRecord::kCounter;
            store<uint8_t>(counter, static_cast<uint8_t>(std::min<uint32_t>(99, load<uint8_t>(counter) + goals)));
        }
        first = record.slot(0).counter();
        second = record.slot(1).counter();
        const uint32_t width = LayoutEntry(kNumberEntry).width();
        const uint32_t x0 = kNumberX - width, x1 = width + kNumberX;
        const uint32_t y0 = goal_side() != 0 ? kBottomY : kTopY;
        const uint32_t y1 = LayoutEntry(kNumberEntry).height() + y0;

        // The timer modulo 64, with the sign of the timer (as C's %).
        const uint32_t now = static_cast<uint32_t>(timer());
        const uint32_t cycle = static_cast<int32_t>(now) >= 0 ? (now & kBlinkMask) : 0u - ((0u - now) & kBlinkMask);
        if (cycle == 0) {
            call_game(kDrawNumber, first, kNumberX, kTopY);
            call_game(kDrawNumber, second, kNumberX, kBottomY);
        } else if (cycle == kHideFrame) {
            hide_rect(0, x0, y0, x1, y1);
        }
        if (timer() != kRedrawFrame) return;
    }
    if (goal_side() == 0) {
        tail_call_game(kDrawNumber, first, kNumberX, kTopY);
    } else {
        tail_call_game(kDrawNumber, second, kNumberX, kBottomY);
    }
}

// hud_draw_countdown_seconds: the countdown banner: clears its rectangle (centred on
// x = 64 from y = 3) and draws the seconds left - the match state's +0x1C
// frame count rounded up to whole seconds, at least 0, modulo 60 - as a
// two-digit number through hud_draw_number_row.
void draw_countdown_seconds(ContextPointer context) {
    constexpr uint32_t kDrawNumber = 0x0C0E8BF2;  // hud_draw_number_row(a, value, digits, b, [stack] x, y, frame, ...)
    constexpr uint32_t kBannerEntry = 0x0C1A9C7A;
    constexpr uint32_t kCentreX = 64, kTop = 3, kDigits = 2, kNumberFrame = 21243;
    constexpr int32_t kFramesPerSecond = 60;
    // Saved r13 and pr.
    GuestFrame frame(8);
    const int32_t frames = HudMatchState(match::MatchContext(context).match_state()).frames();
    int32_t seconds = game_div(wrapping_add(frames, kFramesPerSecond - 1), kFramesPerSecond);
    if (seconds < 0) seconds = 0;
    const uint32_t width = LayoutEntry(kBannerEntry).width();
    // The rectangle's y1 stays pushed under the number's three stack words.
    GuestFrame rectPush(4);
    store<uint32_t>(rectPush[0], LayoutEntry(kBannerEntry).height() + kTop);
    call_game(kSpriteLayerHideRect, 0u, kCentreX - width, kTop, width + kCentreX);
    GuestFrame numberPush(12);
    store<uint32_t>(numberPush[0], kCentreX);
    store<uint32_t>(numberPush[4], kTop);
    store<uint32_t>(numberPush[8], kNumberFrame);
    call_game(kDrawNumber, 1, game_mod(seconds, kFramesPerSecond), kDigits, 0);
}

// hud_draw_minute_marker: in match mode 3, once a whole minute of `frames` has passed
// (a positive multiple of 60), shows the minute marker for `side`: sprite
// 19448 on layer 1, its rectangle cleared on layer 0, and the minute number
// (frames / 60 - 1, modulo 60) drawn with hud_draw_number_row. The x position
// comes from the layout widths of entries +12156 and +18384 (mirrored for
// side 1), the y position from the screen origin and the marker's height.
void draw_minute_marker(ContextPointer context, uint32_t side, int32_t frames) {
    constexpr uint32_t kDrawNumber = 0x0C0E8BF2;  // hud_draw_number_row(a, value, digits, b, [stack] x, y, frame, ...)
    constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;
    constexpr uint32_t kTextEntry = kSpriteLayouts + 12156, kMarkerEntry = kSpriteLayouts + 18384;
    constexpr uint32_t kMarkerFrame = 19448, kNumberFrame = 19406, kDigits = 2;
    constexpr int16_t kModeTimed = 3;
    constexpr int32_t kFramesPerMinute = 60;  // the units of `frames` are the caller's
    if (HudMatchState(match::MatchContext(context).match_state()).phase() != kModeTimed) return;
    // Saved r8..r13, pr and 12 bytes of locals (the y byte, the text entry, the minute).
    GuestFrame frame(40);

    const uint32_t textWidth = LayoutEntry(kTextEntry).width();
    const int32_t markerHalf = centred_half(LayoutEntry(kMarkerEntry).width());
    int32_t x;
    if ((side & 0xFF) == 0) {
        x = centred_half(3 * textWidth) - markerHalf + 3;
    } else {
        store<uint32_t>(frame[4], kTextEntry);
        const int32_t signedWidth = LayoutEntry(kTextEntry).width_signed();
        x = centred_half(3 * textWidth) - markerHalf - 3 * signedWidth + 77;
    }

    int32_t origin;
    {
        GuestFrame push(4);
        store<int32_t>(push[0], -static_cast<int32_t>(LayoutEntry(kMarkerEntry).height_signed()));
        origin = call_game<int32_t>(kScreenOriginY);
    }
    const int32_t y = wrapping_add(wrapping_add(origin, -LayoutEntry(kMarkerEntry).height_signed()), 31);
    store<int8_t>(frame[0], static_cast<int8_t>(y));
    if (!(frames > 0)) return;
    if (game_mod(frames, kFramesPerMinute) != 0) return;
    store<int32_t>(frame[8], game_div(frames, kFramesPerMinute) - 1);

    const uint32_t markerX = static_cast<uint32_t>(x) & 0xFF;
    const uint32_t markerY = load<uint8_t>(frame[0]);
    call_game<uint32_t>(kSpriteLayerAlloc, 1u, markerX, markerY, kMarkerFrame);
    GuestFrame rectPush(4);
    store<uint32_t>(rectPush[0], markerY + LayoutEntry(kMarkerEntry).height());
    call_game(kSpriteLayerHideRect, 0u, markerX, markerY, markerX + LayoutEntry(kMarkerEntry).width());
    GuestFrame numberPush(12);
    store<int32_t>(numberPush[0], x + centred_half(LayoutEntry(kMarkerEntry).width()));
    store<int32_t>(numberPush[4], load<int8_t>(frame[0]) + 1);
    store<uint32_t>(numberPush[8], kNumberFrame);
    call_game(kDrawNumber, 1, game_mod(load<int32_t>(frame[8]), kFramesPerMinute), kDigits, 0);
}

// hud_draw_team_panels: hides the rectangle (63, 7)-(79, 19) on sprite
// layers 0, 1 and 2; each call's pushed y1 stays on the stack under the next
// call's.
void draw_team_panels() {
    constexpr uint32_t kX0 = 63, kY0 = 7, kX1 = 79, kY1 = 19;
    GuestFrame frame(12);  // saved r12, r13 and pr
    GuestFrame firstPush(4);
    store<uint32_t>(firstPush[0], kY1);
    call_game(kSpriteLayerHideRect, 0u, kX0, kY0, kX1);
    GuestFrame secondPush(4);
    store<uint32_t>(secondPush[0], kY1);
    call_game(kSpriteLayerHideRect, 1u, kX0, kY0, kX1);
    GuestFrame thirdPush(4);
    store<uint32_t>(thirdPush[0], kY1);
    call_game(kSpriteLayerHideRect, 2u, kX0, kY0, kX1);
}

// hud_show_golden_banner: clears the banner and shows the golden goal text
// (frame 19514) centred on the row, one unit right, 5 below the screen word
// at 0C362304.
void show_golden_banner() {
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kFrame = 19514, kTop = 5;
    uint32_t y;
    {
        GuestFrame frame(4);  // saved pr
        call_game(kDrawBannerFrame);
        y = call_game<uint32_t>(kScreenWord04) + kTop;
    }
    const uint32_t x = static_cast<uint32_t>(centred(LayoutEntry(kBannerEntry).width()) + 1);
    tail_call_game(kSpriteAlloc, 0u, x, y, kFrame);
}

// hud_show_message_18404: clears sprite layer 5 and shows message frame 18404 centred
// in the banner area.
void show_message_18404() {
    constexpr uint32_t kEntry = 0x0C1A59F0;
    constexpr uint32_t kFrame = 18404, kClearedLayer = 5;
    {
        GuestFrame frame(8);  // saved pr and a local
        call_game(kClearLayerFlags, kClearedLayer);
    }
    const int32_t y = centred_on(kBannerHeight, LayoutEntry(kEntry).height());
    const int32_t x = centred(LayoutEntry(kEntry).width());
    tail_call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kFrame);
}

// hud_show_message_19376: shows message frame 19376 centred in the banner area, 4 units
// higher.
void show_message_19376() {
    constexpr uint32_t kEntry = 0x0C1A70B8;
    constexpr uint32_t kFrame = 19376;
    constexpr int32_t kRaise = 4;
    const int32_t y = centred_on(kBannerHeight, LayoutEntry(kEntry).height()) - kRaise;
    const int32_t x = centred(LayoutEntry(kEntry).width());
    tail_call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kFrame);
}

// hud_draw_banner_box: clears the rectangle of the banner box: the box's layout
// width (entry +17892) either side of x = 40, from one unit above the
// vertically centred frame 2992 down to its height.
void draw_banner_box() {
    constexpr uint32_t kBoxEntry = kSpriteLayouts + 17892;
    constexpr uint32_t kCentredHeight = kSpriteLayouts + 17957;  // u8: height of frame 2992 (+5)
    constexpr uint32_t kLeft = 39, kRight = 41;
    GuestFrame frame(8);  // saved pr and a local
    const uint32_t width = LayoutEntry(kBoxEntry).width();
    const uint32_t y = static_cast<uint32_t>(centred_on(kBannerHeight, load<uint8_t>(kCentredHeight)));
    hide_rect(0, kLeft - width, y - 1, width + kRight, y + LayoutEntry(kBoxEntry).height());
}

// hud_tick_banner_seconds: once per whole second of `frames` (a multiple of 60), from
// the second second on, draws the banner box and the seconds count minus one
// in it as a two-digit number (frame 19366) at x = 40.
void tick_banner_seconds(int32_t frames) {
    constexpr int32_t kFramesPerSecond = 60;
    constexpr uint32_t kEntry = 0x0C1A70B8;
    constexpr uint32_t kNumberX = 40, kNumberFrame = 19366, kDigits = 2;
    GuestFrame frame(8);  // saved r13 and pr
    if (game_mod(frames, kFramesPerSecond) != 0) return;
    const int32_t shown = game_div(frames, kFramesPerSecond) - 1;
    if (shown < 0) return;
    call_game(kDrawBannerBox);
    GuestFrame numberPush(12);
    store<uint32_t>(numberPush[0], kNumberX);
    store<int32_t>(numberPush[4], centred_on(kBannerHeight, LayoutEntry(kEntry).height()));
    store<uint32_t>(numberPush[8], kNumberFrame);
    call_game(kDrawNumberRow, 1, shown, kDigits, 0);
}

// hud_show_boxed_message_19376: draws the banner box and message frame 19376 in it (with the
// second sprite entry point), as hud_show_message_19376 places it.
void show_boxed_message_19376() {
    constexpr uint32_t kEntry = 0x0C1A70B8;
    constexpr uint32_t kFrame = 19376;
    constexpr int32_t kRaise = 4;
    {
        GuestFrame frame(8);  // saved pr and a local
        call_game(kDrawBannerBox);
    }
    const int32_t y = centred_on(kBannerHeight, LayoutEntry(kEntry).height()) - kRaise;
    const int32_t x = centred(LayoutEntry(kEntry).width());
    tail_call_game(kFreeSpritesAt, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kFrame);
}

// hud_draw_score_line: draws the match record's bytes +50 and +86, each capped at 99,
// as two-digit numbers (frame 19406) 5 below the screen word at 0C362304:
// the first at x = 10, the second right-aligned at x = 83. Both getter calls
// run with the number's frame word already pushed.
void draw_score_line(ContextPointer context) {
    constexpr int32_t kMaxShown = 99;
    constexpr uint32_t kFirstByte = 50, kSecondByte = 86;
    constexpr uint32_t kNumberFrame = 19406, kDigits = 2, kTop = 5;
    constexpr uint32_t kFirstX = 10, kSecondRight = 83;
    constexpr uint32_t kSecondEntry = 0x0C1A726E;
    const auto capped = [&](uint32_t offset) {
        const int32_t value = load<uint8_t>(match::MatchRecord(context).address() + offset);
        return value > kMaxShown ? kMaxShown : value;
    };
    GuestFrame frame(12);  // saved r13, pr and the value
    {
        const int32_t value = capped(kFirstByte);
        GuestFrame framePush(4);
        store<uint32_t>(framePush[0], kNumberFrame);
        const uint32_t y = call_game<uint32_t>(kScreenWord04) + kTop;
        GuestFrame positionPush(8);
        store<uint32_t>(positionPush[0], kFirstX);
        store<uint32_t>(positionPush[4], y);
        call_game(kDrawNumberRow, 1, value, kDigits, 0);
    }
    const int32_t value = capped(kSecondByte);
    GuestFrame framePush(4);
    store<uint32_t>(framePush[0], kNumberFrame);
    const uint32_t y = call_game<uint32_t>(kScreenWord04) + kTop;
    GuestFrame positionPush(8);
    store<uint32_t>(positionPush[4], y);
    store<uint32_t>(positionPush[0], kSecondRight - LayoutEntry(kSecondEntry).width());
    call_game(kDrawNumberRow, 1, value, kDigits, 0);
}

// hud_clear_score_frame: clears the two score boxes: the left one (entry 0C1A716C)
// either side of x = 10, the right one either side of x = 83 less the right
// number's width (entry 0C1A726E); each from y = 5, then again moved down by
// the screen word at 0C362304. Every pushed y1 stays on the stack until the
// end.
void draw_score_frame() {
    constexpr uint32_t kBoxEntry = 0x0C1A716C, kSecondEntry = 0x0C1A726E;
    constexpr uint32_t kTop = 5, kLeftCentre = 10, kRightCentre = 83;
    GuestFrame frame(28);  // saved r8..r13 and pr
    uint32_t bottom = LayoutEntry(kBoxEntry).height() + kTop;
    const uint32_t width = LayoutEntry(kBoxEntry).width();
    const uint32_t leftX0 = kLeftCentre - width, leftX1 = width + kLeftCentre;
    GuestFrame push1(4);
    store<uint32_t>(push1[0], bottom);
    call_game(kSpriteLayerHideRect, 0u, leftX0, kTop, leftX1);
    const uint32_t lowerBottom = call_game<uint32_t>(kScreenWord04) + bottom;
    GuestFrame push2(4);
    store<uint32_t>(push2[0], lowerBottom);
    call_game(kSpriteLayerHideRect, 0u, leftX0, call_game<uint32_t>(kScreenWord04) + kTop, leftX1);

    const uint32_t secondWidth = LayoutEntry(kSecondEntry).width();
    const uint32_t boxWidth = LayoutEntry(kBoxEntry).width();
    const uint32_t rightX0 = -secondWidth - boxWidth + kRightCentre;
    const uint32_t rightX1 = boxWidth - secondWidth + kRightCentre;
    GuestFrame push3(4);
    store<uint32_t>(push3[0], bottom);
    call_game(kSpriteLayerHideRect, 0u, rightX0, kTop, rightX1);
    bottom += call_game<uint32_t>(kScreenWord04);
    GuestFrame push4(4);
    store<uint32_t>(push4[0], bottom);
    call_game(kSpriteLayerHideRect, 0u, rightX0, call_game<uint32_t>(kScreenWord04) + kTop, rightX1);
}

// hud_place_scaled_panels: sets the panel scale (0C2855D0) to 3, doubled when the mode
// word at 0C2DCEB8 is 3, and places two copies of sprite 26 on layer 4, the
// second 32 units per scale step to the right; each placed sprite is
// stretched by the scale across and by 3 down and gets flag 0x1000.
void place_scaled_panels() {
    constexpr uint32_t kScale = 0x0C2855D0;  // word
    constexpr uint32_t kMode = 0x0C2DCEB8;  // word
    constexpr uint32_t kInitialScale = 3;
    constexpr int32_t kDoubledMode = 3;
    constexpr uint32_t kLayer = 4, kFrame = 26, kStepX = 32;
    constexpr uint32_t kStretched = 0x1000;
    constexpr float kScaleY = 3.0f;
    GuestFrame frame(12);  // saved r13, fr15 and pr
    store<uint32_t>(kScale, kInitialScale);
    if (load<int32_t>(kMode) == kDoubledMode) {
        store<uint32_t>(kScale, op_ftrc(static_cast<float>(load<int32_t>(kScale)) * 2.0f));
    }
    const auto stretch = [&](uint32_t sprite) {
        if (sprite == 0) return;
        const float scale = static_cast<float>(load<int32_t>(kScale));
        const PlacedSprite placed(sprite);
        placed.set_scale_x(placed.scale_x() * scale);
        placed.set_scale_y(placed.scale_y() * kScaleY);
        placed.set_flags(placed.flags() | kStretched);
    };
    stretch(call_game<uint32_t>(kSpriteAlloc, kLayer, 0u, 0u, kFrame));
    stretch(call_game<uint32_t>(kSpriteAlloc, kLayer, load<uint32_t>(kScale) * kStepX, 0u, kFrame));
}

// hud_clear_centred_box: clears, on sprite layers 0, 1 and 5, the rectangle of a box
// as wide as frame 2006 centred on the row, from y = 14 down to 38 below the
// height of frame 3008. The pushed y1 words stay on the stack until the end.
void clear_centred_box() {
    constexpr uint32_t kWidth = kSpriteLayouts + 12040;  // u8: width of frame 2006 (+4)
    constexpr uint32_t kHeight = kSpriteLayouts + 18053;  // u8: height of frame 3008 (+5)
    constexpr uint32_t kTop = 14, kBottomMargin = 38;
    GuestFrame frame(20);  // saved r10..r13 and pr
    const uint32_t width = load<uint8_t>(kWidth);
    const uint32_t x0 = static_cast<uint32_t>(centred(width));
    const uint32_t bottom = load<uint8_t>(kHeight) + kBottomMargin;
    GuestFrame push1(4);
    store<uint32_t>(push1[0], bottom);
    call_game(kSpriteLayerHideRect, 0u, x0, kTop, x0 + width);
    GuestFrame push2(4);
    store<uint32_t>(push2[0], bottom);
    call_game(kSpriteLayerHideRect, 1u, x0, kTop, x0 + width);
    GuestFrame push3(4);
    store<uint32_t>(push3[0], bottom);
    call_game(kSpriteLayerHideRect, 5u, x0, kTop, x0 + width);
}

// hud_clear_corner_box: clears, on layers 0 and 5, the rectangle from (20, 20) to the
// size of the box at 0C1A599C (+20 across, +31 down); the first pushed y1
// stays on the stack during the second call.
void clear_corner_box() {
    constexpr uint32_t kEntry = 0x0C1A599C;
    constexpr uint32_t kLeft = 20, kTop = 20, kWidthExtra = 20, kHeightExtra = 31;
    GuestFrame frame(12);  // saved r12, r13 and pr
    const uint32_t x1 = LayoutEntry(kEntry).width() + kWidthExtra;
    const uint32_t y1 = LayoutEntry(kEntry).height() + kHeightExtra;
    GuestFrame push1(4);
    store<uint32_t>(push1[0], y1);
    call_game(kSpriteLayerHideRect, 0u, kLeft, kTop, x1);
    GuestFrame push2(4);
    store<uint32_t>(push2[0], y1);
    call_game(kSpriteLayerHideRect, 5u, kLeft, kTop, x1);
}

// hud_reset_gauge_layers: resets the gauge layers: in the match state's mode 9 (s16 at
// +0x12) clears the strip (60, 8)-(60, 14) on layer 0, runs the empty stub
// 0C116BE4 with its layout arguments, and puts layers 5, 2, 3 and 0 back at
// the origin (the last as a tail call).
void reset_gauge_layers(ContextPointer context) {
    constexpr int16_t kModeWithStrip = 9;
    constexpr uint32_t kNoop = 0x0C116BE4;  // hud_panel_slots_hook_noop (empty stub)
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(layer, x, y)
    {
        GuestFrame frame(4);  // saved pr
        if (HudMatchState(match::MatchContext(context).match_state()).strip_mode() == kModeWithStrip) {
            hide_rect(0, 60, 8, 60, 14);
        }
        {
            GuestFrame stackArgument(4);
            store<uint32_t>(stackArgument[0], 1u);
            call_game(kNoop, 44u, 6u, 60u, 30u);
        }
        call_game(kSetSlotPosition, 5u, 0u, 0u);
        call_game(kSetSlotPosition, 2u, 0u, 0u);
        call_game(kSetSlotPosition, 3u, 0u, 0u);
    }
    tail_call_game(kSetSlotPosition, 0u, 0u, 0u);
}

// hud_place_panel_cells: puts `layer` at the origin and fills it with the eight panel
// cells, sprites 27..34, in two columns (x 0 and 64) at y 0, 32, 48 and 56.
void place_panel_cells(uint32_t layer) {
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(layer, x, y)
    constexpr uint32_t kFirstCell = 27, kColumnX = 64;
    constexpr uint32_t kRowY[4] = {0, 32, 48, 56};
    GuestFrame frame(12);  // saved r12, r13 and pr
    call_game(kSetSlotPosition, layer, 0u, 0u);
    for (uint32_t row = 0; row < 4; ++row) {
        call_game(kSpriteAlloc, layer, 0u, kRowY[row], kFirstCell + 2 * row);
        call_game(kSpriteAlloc, layer, kColumnX, kRowY[row], kFirstCell + 2 * row + 1);
    }
}

// hud_show_time_up: clears the banner and prints the "time up" text
// (0C16D89C) centred on the row like the golden goal banner. The text
// address is kept on the stack across the getter call.
void show_time_up() {
    constexpr uint32_t kTextPrintAt = 0x0C0E8CE8;  // text_print_at(layer, x, y, text)
    constexpr uint32_t kText = 0x0C16D89C;
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 5;
    uint32_t y;
    {
        GuestFrame frame(4);  // saved pr
        call_game(kDrawBannerFrame);
        GuestFrame savedText(4);
        store<uint32_t>(savedText[0], kText);
        y = call_game<uint32_t>(kScreenWord04) + kTop;
    }
    const uint32_t x = static_cast<uint32_t>(centred(LayoutEntry(kBannerEntry).width()) + 1);
    tail_call_game(kTextPrintAt, 0u, x, y, kText);
}

// hud_show_half_time: the same for the "half time" text (0C16D8A8).
void show_half_time() {
    constexpr uint32_t kTextPrintAt = 0x0C0E8CE8;  // text_print_at(layer, x, y, text)
    constexpr uint32_t kText = 0x0C16D8A8;
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 5;
    uint32_t y;
    {
        GuestFrame frame(4);  // saved pr
        call_game(kDrawBannerFrame);
        GuestFrame savedText(4);
        store<uint32_t>(savedText[0], kText);
        y = call_game<uint32_t>(kScreenWord04) + kTop;
    }
    const uint32_t x = static_cast<uint32_t>(centred(LayoutEntry(kBannerEntry).width()) + 1);
    tail_call_game(kTextPrintAt, 0u, x, y, kText);
}

// hud_show_result_banner: the result banner, centred like the time-up text, 5 rows below the screen word: with both
// sides' slots in use (byte +24 of the match record's slots 0 and 1) the text " P  WINS " (0C16D8B4) and, five columns
// further right, the winner's number sprite (19407 or 19408 from 0C199796; the winner from match_second_side_won) - a
// tail call; otherwise " YOU WIN " (0C16D8C0) when the winner's slot is in use, else "GAME SET! " (0C16D8CC), as
// a tail call. Each text address is kept on the stack across the screen-word call.
void show_result_banner(ContextPointer context) {
    constexpr uint32_t kTextPrintAt = 0x0C0E8CE8;  // text_print_at(layer, x, y, text)
    constexpr uint32_t kSecondSideWon = 0x0C0E9B1A;  // match_second_side_won() -> 0 / 1
    constexpr uint32_t kPlayerWinsText = 0x0C16D8B4, kYouWinText = 0x0C16D8C0, kGameSetText = 0x0C16D8CC;
    constexpr uint32_t kWinnerSprites = 0x0C199796;  // s16 per side
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 5;
    constexpr int32_t kNumberColumns = 6;
    constexpr uint32_t kMatchRecord = 0x0C, kSlots = 36, kSlotSize = 36, kSlotInUse = 24;
    const auto slot_in_use = [&](uint32_t side) {
        return load<int8_t>(load<uint32_t>(context.address + kMatchRecord) + kSlots + kSlotSize * side + kSlotInUse);
    };
    const auto text_row = [&](uint32_t text) {
        GuestFrame savedText(4);
        store<uint32_t>(savedText[0], text);
        return call_game<uint32_t>(kScreenWord04) + kTop;
    };
    const auto text_column = [] { return static_cast<uint32_t>(centred(LayoutEntry(kBannerEntry).width()) + 1); };
    bool bothInUse;
    uint32_t text = 0, y, numberX = 0;
    int32_t sprite = 0;
    {
        // Saved r10..r13, pr and 12 bytes of locals.
        GuestFrame frame(32);
        const uint32_t winner = call_game<uint32_t>(kSecondSideWon);
        call_game(kDrawBannerFrame);
        bothInUse = slot_in_use(0) != 0 && slot_in_use(1) != 0;
        if (bothInUse) {
            const uint32_t textY = text_row(kPlayerWinsText);
            call_game(kTextPrintAt, 0u, text_column(), textY, kPlayerWinsText);
            sprite = load<int16_t>(kWinnerSprites + 2 * winner);
            y = call_game<uint32_t>(kScreenWord04) + kTop;
            numberX = static_cast<uint32_t>(centred(LayoutEntry(kBannerEntry).width()) + kNumberColumns);
        } else {
            text = slot_in_use(winner) != 0 ? kYouWinText : kGameSetText;
            y = text_row(text);
        }
    }
    if (bothInUse) {
        tail_call_game(kSpriteAlloc, 0u, numberX, y, sprite);
        return;
    }
    tail_call_game(kTextPrintAt, 0u, text_column(), y, text);
}

// hud_clear_banner_rows: clears the banner rows on layers 0 and 1: the full width (0..80) from 4 rows below the screen
// word at 0C362304, as high as the banner entry 0C1A7274. The pushed y1 of the first clear stays on the stack for the
// second.
void clear_banner_rows() {
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTopOffset = 4;
    constexpr uint32_t kLeft = 0;
    // Saved r12, r13 and pr.
    GuestFrame frame(12);
    const uint32_t top = call_game<uint32_t>(kScreenWord04) + kTopOffset;
    const uint32_t bottom = top + LayoutEntry(kBannerEntry).height();
    PushedWords first{bottom};
    call_game(kSpriteLayerHideRect, 0u, kLeft, top, static_cast<uint32_t>(kRowWidth));
    PushedWords second{bottom};
    call_game(kSpriteLayerHideRect, 1u, kLeft, top, static_cast<uint32_t>(kRowWidth));
}

// hud_clear_stat_boxes: clears the two stat boxes on layer 0: the left one from
// (4, 33) - its size from layout entries 2039, 2041, 2043 and frame 3004 -
// the right one ending at x = 76, each again moved down by the screen
// origin. The layout bytes are read signed and the sums kept as bytes, as
// the original does; every pushed y1 stays on the stack until the end.
void clear_stat_boxes() {
    constexpr uint32_t kEntry2039 = kSpriteLayouts + 12234, kEntry2043 = kSpriteLayouts + 12258;
    constexpr uint32_t kHeight3004 = kSpriteLayouts + 18029, kHeight2041 = kSpriteLayouts + 12251;
    constexpr uint32_t kLeft = 4, kTop = 33, kRight = 76, kHeightExtra = 34, kWidthExtra = 4;
    const auto byte = [](uint32_t address) { return static_cast<int32_t>(load<int8_t>(address)); };
    GuestFrame frame(36);  // saved r10..r13, pr and 16 bytes of locals
    const uint32_t height =
        static_cast<uint8_t>(byte(kEntry2039 + 5) + byte(kHeight3004) + byte(kHeight2041) + kHeightExtra);
    const uint32_t width = static_cast<uint8_t>(2 * byte(kEntry2043 + 4) + byte(kEntry2039 + 4) + kWidthExtra);

    GuestFrame push1(4);
    store<uint32_t>(push1[0], height);
    call_game(kSpriteLayerHideRect, 0u, kLeft, kTop, width);
    const uint32_t lowerHeight = call_game<uint32_t>(kScreenOriginY) + height;
    GuestFrame push2(4);
    store<uint32_t>(push2[0], lowerHeight);
    call_game(kSpriteLayerHideRect, 0u, kLeft, call_game<uint32_t>(kScreenOriginY) + kTop, width);

    // The right box spans the same widths leftwards from x = 76 (the
    // original recomputes its right edge as left + widths, i.e. 76).
    const uint32_t left = static_cast<uint8_t>(-2 * byte(kEntry2043 + 4) - byte(kEntry2039 + 4) + kRight);
    GuestFrame push3(4);
    store<uint32_t>(push3[0], height);
    call_game(kSpriteLayerHideRect, 0u, left, kTop, kRight);
    const uint32_t lowerHeight2 = call_game<uint32_t>(kScreenOriginY) + height;
    GuestFrame push4(4);
    store<uint32_t>(push4[0], lowerHeight2);
    call_game(kSpriteLayerHideRect, 0u, left, call_game<uint32_t>(kScreenOriginY) + kTop, kRight);
}

// hud_clear_player_card: in match phase 3, clears the player card rectangles on
// layers 0 and 1: one at x = 3 three layout widths (entry 2026) wide, one as
// wide ending at x = 77 less three times the width of entry 0C1A5A14; both
// from 31 below the screen origin less the height of entry 3064, as tall as
// entries 3064, 2026 and frame 2032 together.
void clear_player_card(ContextPointer context) {
    constexpr uint32_t kEntry2026 = kSpriteLayouts + 12156, kEntry3064 = kSpriteLayouts + 18384;
    constexpr uint32_t kHeight2032 = kSpriteLayouts + 12197;
    constexpr uint32_t kRightEntry = 0x0C1A5A14;
    constexpr int16_t kPhaseShown = 3;
    constexpr uint32_t kLeft = 3, kTopOffset = 31, kRightEdge = 77;
    GuestFrame frame(44);  // saved r8, r10..r13, pr and 20 bytes of locals
    const uint32_t width = static_cast<uint16_t>(3 * LayoutEntry(kEntry2026).width());
    const uint32_t height = static_cast<uint16_t>(LayoutEntry(kEntry3064).height() + load<uint8_t>(kHeight2032) +
                                                  LayoutEntry(kEntry2026).height() + 1);
    if (HudMatchState(match::MatchContext(context).match_state()).phase() != kPhaseShown) return;
    const int32_t raise = -static_cast<int32_t>(LayoutEntry(kEntry3064).height_signed());
    const uint32_t top = static_cast<uint8_t>(call_game<uint32_t>(kScreenOriginY) + raise + kTopOffset);
    const uint32_t bottom = top + height;
    const auto hide = [&](uint32_t layer, uint32_t x0, uint32_t x1, GuestFrame& push) {
        store<uint32_t>(push[0], bottom);
        call_game(kSpriteLayerHideRect, layer, x0, top, x1);
    };
    GuestFrame push1(4);
    hide(0, kLeft, width + kLeft, push1);
    GuestFrame push2(4);
    hide(1, kLeft, width + kLeft, push2);
    const uint32_t right =
        static_cast<uint8_t>(-3 * static_cast<int32_t>(LayoutEntry(kRightEntry).width_signed()) + kRightEdge);
    GuestFrame push3(4);
    hide(0, right, width + right, push3);
    GuestFrame push4(4);
    hide(1, right, width + right, push4);
}

// hud_draw_team_header: the team header: the rows of both teams (hud_draw_side_rows at the
// centre of the box at 0C1A599C, at y 14 and 30) and the match record's
// bytes +50 and +86 as numbers at (40, 22) and (40, 38) (the second a tail
// call).
void draw_team_header(ContextPointer context) {
    constexpr uint32_t kDrawTeamRows = 0x0C0E97CA;  // hud_draw_side_rows(x, first y, second y)
    constexpr uint32_t kDrawNumber = 0x0C0EAB2C;  // hud_draw_centred_number(value, x, y)
    constexpr uint32_t kBoxEntry = 0x0C1A599C;
    constexpr uint32_t kRowsY = 14, kSecondRowsY = 30, kNumberX = 40, kFirstY = 22, kSecondY = 38;
    const uint32_t record = match::MatchRecord(context).address();
    const int8_t first = ScoreBytes(record).first();
    const int8_t second = ScoreBytes(record).second();
    {
        GuestFrame frame(16);  // saved pr and 12 bytes of locals
        call_game(kDrawTeamRows, context, static_cast<uint32_t>(centred(LayoutEntry(kBoxEntry).width())), kRowsY,
                  kSecondRowsY);
        call_game(kDrawNumber, static_cast<uint32_t>(static_cast<uint8_t>(first)), kNumberX, kFirstY);
    }
    tail_call_game(kDrawNumber, static_cast<uint32_t>(static_cast<uint8_t>(second)), kNumberX, kSecondY);
}

// hud_place_panel_four_cells: fills panel layer 4 with the panel cells (hud_place_panel_cells) and
// continues, as a tail call, into the code at 0C0A5E08 (which draws frames
// 21015 and 21014 on layer 2 and the table corners).
void hide_panel_four() {
    constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;  // hud_place_panel_cells(layer)
    constexpr uint32_t kDrawPanelFrames = 0x0C0A5E08;
    constexpr uint32_t kPanelLayer = 4;
    {
        GuestFrame frame(4);  // saved pr
        call_game(kPlacePanelCells, kPanelLayer);
    }
    tail_call_game(kDrawPanelFrames);
}

// hud_draw_caption_bars @0C0EAC5E: a caption sprite at (3, word04 + 7) on layer 0 and two bars of sprite 17856 on
// layer 1 - presumably the letterbox of a replay - at (-10, -2) and (-10, origin y + 56), each stretched 100 times
// across and flagged 0x1000, the top bar's height scaled by word04 + 8 and the bottom one's by 6 - origin y. The
// caption is 19460 when the context's +0x08 record holds 3 at +0x70 and the match state's halfword +4 is not 1;
// otherwise 19461 when the replay byte 0C29E16E is clear and the state's halfword +0x12 is 10, or its halfword +4
// is 1; otherwise a random digit picks it: 19458 for 1..3, 19462 for 4..6 and 19459 for the others.
void draw_caption_bars(ContextPointer context) {
    constexpr uint32_t kRandomFloat = 0x0C10AA1C;  // rand_float_abs() -> [0, 1)
    constexpr uint32_t kRecord08 = 0x08, kRecordWord70 = 0x70, kMatchState = 0x34;
    constexpr uint32_t kStateHalf04 = 0x04, kStateHalf12 = 0x12;
    constexpr uint32_t kReplayByte = 0x0C29E16E;  // s8
    constexpr int32_t kRecordWordCaption = 3, kStateCaption = 1, kStateHalf12Caption = 10;
    constexpr int32_t kCaptionRecord = 19460, kCaptionState = 19461;
    constexpr int32_t kCaptionLow = 19458, kCaptionMiddle = 19462, kCaptionHigh = 19459;
    constexpr uint32_t kCaptionLayer = 0, kCaptionX = 3, kCaptionY = 7;
    constexpr uint32_t kBarLayer = 1;
    constexpr int32_t kBarX = -10, kTopBarY = -2, kBottomBarY = 56, kBarFrame = 17856;
    constexpr float kBarStretch = 100.0f, kTopBarExtra = 8.0f, kBottomBarExtra = 6.0f, kDigits = 10.0f;
    constexpr uint32_t kStretched = 0x1000;
    // Saved r8, r11..r13, fr15 and pr.
    GuestFrame frame(24);

    const auto state_half = [&](uint32_t offset) {
        return load<int16_t>(load<uint32_t>(context.address + kMatchState) + offset);
    };
    const auto place_caption = [&](int32_t caption) {
        const uint32_t y = call_game<uint32_t>(kScreenWord04) + kCaptionY;
        call_game(kSpriteAlloc, kCaptionLayer, kCaptionX, y, caption);
    };
    if (load<int32_t>(load<uint32_t>(context.address + kRecord08) + kRecordWord70) == kRecordWordCaption &&
        state_half(kStateHalf04) != kStateCaption) {
        place_caption(kCaptionRecord);
    } else if ((load<int8_t>(kReplayByte) == 0 && state_half(kStateHalf12) == kStateHalf12Caption) ||
               state_half(kStateHalf04) == kStateCaption) {
        place_caption(kCaptionState);
    } else {
        const float random = call_game<float>(kRandomFloat);
        const int32_t digit = game_mod(static_cast<int32_t>(op_ftrc(random * kDigits)), 10);
        if (digit == 1 || digit == 2 || digit == 3) {
            place_caption(kCaptionLow);
        } else if (digit == 4 || digit == 5 || digit == 6) {
            place_caption(kCaptionMiddle);
        } else {
            place_caption(kCaptionHigh);
        }
    }

    const uint32_t topBar = call_game<uint32_t>(kSpriteAlloc, kBarLayer, kBarX, kTopBarY, kBarFrame);
    if (topBar != 0) {
        const PlacedSprite bar(topBar);
        bar.set_scale_x(bar.scale_x() * kBarStretch);
        const float height = static_cast<float>(call_game<int32_t>(kScreenWord04)) + kTopBarExtra;
        bar.set_scale_y(bar.scale_y() * height);
        bar.set_flags(bar.flags() | kStretched);
    }
    const uint32_t bottomY = call_game<uint32_t>(kScreenOriginY) + kBottomBarY;
    const uint32_t bottomBar = call_game<uint32_t>(kSpriteAlloc, kBarLayer, kBarX, bottomY, kBarFrame);
    if (bottomBar != 0) {
        const PlacedSprite bar(bottomBar);
        bar.set_scale_x(bar.scale_x() * kBarStretch);
        const float height = -static_cast<float>(call_game<int32_t>(kScreenOriginY)) + kBottomBarExtra;
        bar.set_scale_y(bar.scale_y() * height);
        bar.set_flags(bar.flags() | kStretched);
    }
}

// hud_show_clock_each_second: on every whole second of the match clock (the match state's +48, in frames, once positive) draws
// the clock through 0C0E981A (layer 0, the seconds, x centring the banner entry 0C1A7274 plus one, 5 below the
// screen word at 0C362304), which shows them as minutes and seconds.
void show_clock_each_second(ContextPointer context) {
    constexpr uint32_t kClockFrames = 48;  // match state: s32
    constexpr int32_t kFramesPerSecond = 60;
    constexpr uint32_t kDrawClock = 0x0C0E981A;  // 0C0E981A(layer, seconds, x, y)
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 5;
    const auto clock = [&context]() {
        return load<int32_t>(match::MatchContext(context).match_state() + kClockFrames);
    };
    int32_t seconds, x;
    uint32_t y;
    {
        GuestFrame frame(12);  // pr and two locals
        if (clock() <= 0) return;
        if (game_mod(clock(), kFramesPerSecond) != 0) return;
        seconds = game_div(clock(), kFramesPerSecond);
        y = call_game<uint32_t>(kScreenWord04) + kTop;
        x = centred(LayoutEntry(kBannerEntry).width()) + 1;
    }
    tail_call_game(kDrawClock, 0u, seconds, x, y);
}

// hud_show_time_banner: clears the banner and shows what the match record's +9 byte calls for: 0, the match clock (as
// hud_show_clock_each_second places it) one second ahead; 1, the golden banner; 2, the V-goal text, or the golden goal text when
// the first byte of the block at 0C2DB4B4 is set. Other values leave the banner empty.
void show_time_banner(ContextPointer context) {
    constexpr uint32_t kClockFrames = 48;  // match state: s32
    constexpr int32_t kFramesPerSecond = 60;
    constexpr uint32_t kRecordKind = 9;  // match record: u8
    constexpr uint8_t kKindClock = 0, kKindGolden = 1, kKindGoalText = 2;
    constexpr uint32_t kGoalTextChoice = 0x0C2DB4B4;  // s8
    constexpr uint32_t kDrawClock = 0x0C0E981A;  // 0C0E981A(layer, seconds, x, y)
    constexpr uint32_t kShowGoldenBanner = 0x0C0E9A34;  // hud_show_golden_banner()
    constexpr uint32_t kShowVGoalText = 0x0C0E9A62;  // hud_show_vgoal_text()
    constexpr uint32_t kShowGoldenGoalText = 0x0C0E9A90;  // hud_show_ggoal_text()
    constexpr uint32_t kBannerEntry = 0x0C1A7274;
    constexpr uint32_t kTop = 5;
    int32_t seconds, x = 0;
    uint32_t y = 0;
    uint8_t kind;
    {
        GuestFrame frame(8);  // pr and the seconds
        const int32_t clock = load<int32_t>(match::MatchContext(context).match_state() + kClockFrames);
        seconds = game_div(clock, kFramesPerSecond) + 1;
        call_game(kDrawBannerFrame);
        kind = load<uint8_t>(match::MatchRecord(context).address() + kRecordKind);
        if (kind == kKindClock) {
            y = call_game<uint32_t>(kScreenWord04) + kTop;
            x = centred(LayoutEntry(kBannerEntry).width()) + 1;
        }
    }
    if (kind == kKindClock) {
        tail_call_game(kDrawClock, 0u, seconds, x, y);
    } else if (kind == kKindGolden) {
        tail_call_game(kShowGoldenBanner);
    } else if (kind == kKindGoalText) {
        tail_call_game(load<int8_t>(kGoalTextChoice) == 0 ? kShowVGoalText : kShowGoldenGoalText);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E994C, hud_draw_banner_frame, game::hud::draw_banner_frame)
VS2_GAME_FUNCTION(0x0C0A5E50, hud_draw_score_row, game::hud::draw_score_row)
VS2_GAME_FUNCTION(0x0C09B44C, hud_hide_meter_text, game::hud::hide_meter_text)
VS2_GAME_FUNCTION(0x0C0E8BA4, hud_reset_layer_offsets, game::hud::reset_layer_offsets)
VS2_GAME_FUNCTION(0x0C10742A, hud_hide_side_markers, game::hud::hide_side_markers)
VS2_GAME_FUNCTION(0x0C107486, hud_hide_second_side_markers, game::hud::hide_side_markers_b)
VS2_GAME_FUNCTION(0x0C0EAB7C, hud_draw_side_scores, game::hud::draw_side_scores)
VS2_GAME_FUNCTION(0x0C1085D4, hud_draw_countdown_seconds, game::hud::draw_countdown_seconds)
VS2_GAME_FUNCTION(0x0C0EA90C, hud_draw_minute_marker, game::hud::draw_minute_marker)
VS2_GAME_FUNCTION(0x0C10DF1C, hud_draw_sprite_row, game::hud::draw_sprite_row)
VS2_GAME_FUNCTION(0x0C0E8E74, hud_draw_team_panels, game::hud::draw_team_panels)
VS2_GAME_FUNCTION(0x0C0E9A34, hud_show_golden_banner, game::hud::show_golden_banner)
VS2_GAME_FUNCTION(0x0C0E9CE2, hud_show_message_18404, game::hud::show_message_18404)
VS2_GAME_FUNCTION(0x0C0E9D7C, hud_show_message_19376, game::hud::show_message_19376)
VS2_GAME_FUNCTION(0x0C0E9E3C, hud_draw_banner_box, game::hud::draw_banner_box)
VS2_GAME_FUNCTION(0x0C0E9DAE, hud_tick_banner_seconds, game::hud::tick_banner_seconds)
VS2_GAME_FUNCTION(0x0C0E9E82, hud_show_boxed_message_19376, game::hud::show_boxed_message_19376)
VS2_GAME_FUNCTION(0x0C0E9EBC, hud_draw_score_line, game::hud::draw_score_line)
VS2_GAME_FUNCTION(0x0C0E9F58, hud_clear_score_frame, game::hud::draw_score_frame)
VS2_GAME_FUNCTION(0x0C0EA02E, hud_place_scaled_panels, game::hud::place_scaled_panels)
VS2_GAME_FUNCTION(0x0C0EAFF4, hud_clear_centred_box, game::hud::clear_centred_box)
VS2_GAME_FUNCTION(0x0C0EB0C2, hud_clear_corner_box, game::hud::clear_corner_box)
VS2_GAME_FUNCTION(0x0C0EC024, hud_reset_gauge_layers, game::hud::reset_gauge_layers)
VS2_GAME_FUNCTION(0x0C0ECB9C, hud_place_panel_cells, game::hud::place_panel_cells)
VS2_GAME_FUNCTION(0x0C0E9ABE, hud_show_time_up, game::hud::show_time_up)
VS2_GAME_FUNCTION(0x0C0EA7D4, hud_clear_stat_boxes, game::hud::clear_stat_boxes)
VS2_GAME_FUNCTION(0x0C0EAA64, hud_clear_player_card, game::hud::clear_player_card)
VS2_GAME_FUNCTION(0x0C0EAF7C, hud_draw_team_header, game::hud::draw_team_header)
VS2_GAME_FUNCTION(0x0C0A5E44, hud_place_panel_four_cells, game::hud::hide_panel_four)
VS2_GAME_FUNCTION(0x0C0EAC5E, hud_draw_caption_bars, game::hud::draw_caption_bars)
VS2_GAME_FUNCTION(0x0C0E98F8, hud_show_clock_each_second, game::hud::show_clock_each_second)
VS2_GAME_FUNCTION(0x0C0E99A6, hud_show_time_banner, game::hud::show_time_banner)
VS2_GAME_FUNCTION(0x0C0E9AEC, hud_show_half_time, game::hud::show_half_time)
VS2_GAME_FUNCTION(0x0C0E9FEE, hud_clear_banner_rows, game::hud::clear_banner_rows)
VS2_GAME_FUNCTION(0x0C0E9B94, hud_show_result_banner, game::hud::show_result_banner)
