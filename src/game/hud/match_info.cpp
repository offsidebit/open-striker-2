// The match information panel drawn over the play screen: the team panels and
// the banner frame, a title bar across the top (sprite 19450 centred on the
// 80-unit row between its caps 19449), the status sprite of each side's slot
// state code (s16 frames at 0C16D478), the score frame and line, the level
// meter's tag when the meter is on, and for each side its count at 0C2C0248:
// up to five icons in a row, or a framed number above that.
//
// Every y is offset by the screen word at 0C362304, which the original reads
// again for each sprite.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kScreenWord = 0x0C122514;        // gd_status_first_word_get()
constexpr uint32_t kDrawTeamPanels = 0x0C0E8E74;    // hud_draw_team_panels()
constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
constexpr uint32_t kClearScoreFrame = 0x0C0E9F58;   // hud_clear_score_frame()
constexpr uint32_t kDrawScoreLine = 0x0C0E9EBC;     // hud_draw_score_line()
// hud_draw_number_row(options, value, digits, layer, [stack] x, y, frame)
constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;

constexpr uint32_t kLayoutEntrySize = 6;
constexpr uint32_t kLayoutIndexMask = 0xFFFFBFFF;   // the frame number without its 0x4000 flag

constexpr uint32_t kStatusSprites = 0x0C16D478;     // s16 frame per slot state code
constexpr uint32_t kMeterEnableA = 0x0C2E6750, kMeterEnableB = 0x0C2E6754;   // words of the level meter
constexpr uint32_t kStatsFlag = 0x0C2DB4B5;         // u8
constexpr uint32_t kSideCounts = 0x0C2C0248;        // s32 per side

constexpr uint32_t kTitleBar = 19450, kTitleCap = 19449;
constexpr uint32_t kMeterTag = 19320;
constexpr uint32_t kCountIconFlagged = 19350;       // while the statistics flag is 1
constexpr uint32_t kCountIconPlain = 19352;
constexpr uint32_t kRightSideMark = 19351;          // its width places the second side's count
constexpr uint32_t kNumberFrame = 18391;            // the count's number sprites (digit 0)

constexpr int32_t kRowWidth = 80;
constexpr uint32_t kTitleLayer = 1, kPanelLayer = 0;

LayoutEntry layout(uint32_t frame) {
    return LayoutEntry(kSpriteLayouts + kLayoutEntrySize * (frame & kLayoutIndexMask));
}

uint32_t screen_word() { return call_game<uint32_t>(kScreenWord); }

uint32_t place(uint32_t layer, int32_t x, uint32_t y, uint32_t frame) {
    return call_game<uint32_t>(kSpriteAlloc, layer, x, y, frame);
}

// (kRowWidth - width) / 2, rounded toward zero as the original's addc/shar does.
int32_t centred(uint32_t width) {
    const int32_t margin = kRowWidth - static_cast<int32_t>(width);
    return (margin + (0 > margin ? 1 : 0)) >> 1;
}

// Whether the level meter is shown: either enable word set and the match record's mode 0.
bool meter_shown(ContextPointer context) {
    if (load<uint32_t>(kMeterEnableA) == 0 && load<uint32_t>(kMeterEnableB) == 0) return false;
    return match::MatchRecord(context).mode() == 0;
}

}  // namespace

// hud_draw_match_info: draws the match information panel (see the top of the file).
void draw_match_info(ContextPointer context) {
    constexpr uint32_t kTitleY = 4, kStatusY = 5, kMeterGap = 4, kCountGap = 4, kNumberDrop = 2;
    constexpr int32_t kCapLeftX = 1, kCapRightEdge = 79;
    constexpr int32_t kFirstStatusX = 2, kSecondStatusEdge = 86;
    constexpr int32_t kMeterLeftX = 1, kMeterRightEdge = 79;
    constexpr int32_t kFirstCountX = 3, kSecondNumberEdge = 76, kSecondIconsEdge = 78;
    constexpr int32_t kMostIcons = 5;
    constexpr int32_t kDigitSteps[] = {9, 99, 999};   // each one passed widens the number by a digit
    constexpr uint32_t kNumberDigits = 3;
    constexpr float kIconShiftX = 2.0f, kIconShiftY = 4.0f;
    constexpr uint32_t kSides = 2;

    SavedMacl savedMacl;
    // Saved r8..r13, fr14, fr15, pr, macl and 28 bytes of locals.
    GuestFrame frame(68);
    call_game(kDrawTeamPanels);
    const match::MatchRecord record(context);
    const int32_t firstState = record.slot(0).state();
    const int32_t secondState = record.slot(1).state();
    call_game(kDrawBannerFrame);

    // The title bar and its two caps.
    {
        const uint32_t y = screen_word() + kTitleY;
        place(kTitleLayer, centred(layout(kTitleBar).width()), y, kTitleBar);
    }
    place(kTitleLayer, kCapLeftX, screen_word() + kTitleY, kTitleCap);
    {
        const uint32_t y = screen_word() + kTitleY;
        place(kTitleLayer, kCapRightEdge - static_cast<int32_t>(layout(kTitleCap).width()), y, kTitleCap);
    }

    // The sides' status sprites; the frame is kept on the stack across the screen-word call.
    {
        const uint32_t sprite =
            static_cast<uint32_t>(load<int16_t>(kStatusSprites + 2 * static_cast<uint32_t>(firstState)));
        uint32_t y;
        {
            PushedWords pushed{sprite};
            y = screen_word() + kStatusY;
        }
        place(kPanelLayer, kFirstStatusX, y, sprite);
    }
    {
        const uint32_t sprite =
            static_cast<uint32_t>(load<int16_t>(kStatusSprites + 2 * static_cast<uint32_t>(secondState)));
        uint32_t y;
        int32_t x;
        {
            PushedWords pushed{sprite};
            y = screen_word() + kStatusY;
            x = kSecondStatusEdge - static_cast<int32_t>(layout(kTitleCap).width());
        }
        place(kPanelLayer, x, y, sprite);
    }

    call_game(kClearScoreFrame);
    call_game(kDrawScoreLine);

    // The level meter's tag under the title: left while the match record's current slot is 0, else right.
    if (meter_shown(context)) {
        const uint32_t capHeight = layout(kTitleCap).height();
        uint32_t y;
        {
            PushedWords pushed{capHeight};
            y = screen_word() + capHeight + kMeterGap;
        }
        const int32_t x = match::MatchRecord(context).current_slot() == 0
                              ? kMeterLeftX
                              : kMeterRightEdge - static_cast<int32_t>(layout(kMeterTag).width());
        place(kPanelLayer, x, y, kMeterTag);
    }

    // Each side's count: icons left to right for the first side, right to left for the second.
    const uint32_t icon = load<int8_t>(kStatsFlag) == 1 ? kCountIconFlagged : kCountIconPlain;
    for (uint32_t side = 0; side < kSides; ++side) {
        // Below the meter tag on the side that shows it.
        const bool belowTag =
            meter_shown(context) && match::MatchRecord(context).current_slot() == static_cast<int32_t>(side);
        uint32_t y = belowTag ? layout(kTitleCap).height() + layout(kMeterTag).height() : layout(kTitleCap).height();
        y = y + screen_word() + kCountGap;
        const uint32_t count = kSideCounts + 4 * side;
        if (load<int32_t>(count) > kMostIcons) {
            int32_t x =
                side != 0 ? kSecondNumberEdge - static_cast<int32_t>(layout(kRightSideMark).width()) : kFirstCountX;
            const uint32_t sprite = place(kPanelLayer, x, y, icon);
            if (sprite != 0) {
                store<float>(sprite + 4, load<float>(sprite + 4) + kIconShiftX);
                store<float>(sprite + 8, load<float>(sprite + 8) + kIconShiftY);
            }
            // The number right of the icon, its right edge moved one digit per power of ten.
            x += static_cast<int32_t>(layout(icon).width());
            y += kNumberDrop;
            for (const int32_t step : kDigitSteps) {
                if (load<int32_t>(count) > step) x += static_cast<int32_t>(layout(kNumberFrame).width());
            }
            PushedWords pushed{kNumberFrame, y, static_cast<uint32_t>(x)};
            call_game(kDrawNumberRow, 0u, load<uint32_t>(count) & 0xFFFF, kNumberDigits, kPanelLayer);
        } else {
            for (int32_t n = 1; !(n > load<int32_t>(count)); ++n) {
                const int32_t offset =
                    static_cast<int32_t>(multiply_32(static_cast<uint32_t>(n - 1), layout(icon).width()));
                const int32_t x = side != 0
                                      ? kSecondIconsEdge - static_cast<int32_t>(layout(kRightSideMark).width()) - offset
                                      : offset + kFirstCountX;
                place(kPanelLayer, x, y, icon);
            }
        }
    }
}

// hud_draw_goal_points_panel @0C0E8EAC: the goal-of-the-day points panel shown after a goal, in match state 5 or in
// stage 11 step 10 - otherwise just the team panels (a tail jump). A title sprite (18402; while a goal is clear to
// score in mode 8, sprite 17864 faded to half and stretched five by two times, with 17868 over it), `marks` mark
// sprites (at most 10, 18401) at the positions of row `marks - 1` of the table at 0C16D560 (ten rows of ten x, y
// word pairs), and the points (at most 999) as a three-digit number row, or three dashes when they are negative.
// Every y is offset by the screen word, which the original reads again for each sprite; the words it pushes for the
// number row are pushed around those reads as in the original.
void draw_goal_points_panel(int32_t points, int32_t marks, ContextPointer context) {
    constexpr uint32_t kClearToScore = 0x0C0ACD7C;  // goal_is_clear_to_score() -> 0 / 1
    constexpr uint32_t kStateCode = 4, kStateMode = 8, kStateStage = 16, kStateStep = 18;  // match state: s16
    constexpr int16_t kPointsState = 5, kPointsStage = 11, kPointsStep = 10, kClearMode = 8;
    constexpr uint32_t kMarkPositions = 0x0C16D560, kMarkRowBytes = 80, kMarkPositionBytes = 8;
    constexpr int32_t kMostMarks = 10, kMostPoints = 999;
    constexpr uint32_t kTitle = 18402, kClearTitle = 17864, kClearTitleOver = 17868, kMark = 18401;
    constexpr uint32_t kDash = 18400, kDigit = 18391;
    constexpr uint32_t kMarkLayer = 0, kTitleLayer = 1, kTitleOverLayer = 2, kNumberLayer = 0;
    constexpr int32_t kTitleX = 71, kNumberX = 74, kDashesEndX = 71;
    constexpr uint32_t kTitleY = 7, kClearTitleY = 8, kNumberY = 8;
    constexpr uint32_t kNumberDigits = 3;
    constexpr uint32_t kSpriteX = 4, kSpriteY = 8, kSpriteScaleX = 16, kSpriteScaleY = 20, kSpriteAlpha = 44;
    constexpr float kTitleFade = 0.5f, kTitleStretchX = 5.0f, kTitleStretchY = 2.0f, kTitleRaise = 1.0f;
    constexpr float kOverFade = 0x1.999998p-3f;     // 0.19999999 (0x3E4CCCCC)
    constexpr float kOverStretchX = 0x1.5ffffep+2f; // 5.4999995 (0x40AFFFFF)
    constexpr float kOverStretchY = 2.5f, kOverShiftX = 2.0f, kOverRaise = 3.0f;
    const auto scale = [](uint32_t sprite, uint32_t field, float factor) {
        store<float>(sprite + field, load<float>(sprite + field) * factor);
    };
    const auto shift = [](uint32_t sprite, uint32_t field, float amount) {
        store<float>(sprite + field, load<float>(sprite + field) - amount);
    };

    const uint32_t state = match::MatchContext(context).match_state();
    if (load<int16_t>(state + kStateCode) != kPointsState &&
        (load<int16_t>(state + kStateStage) != kPointsStage || load<int16_t>(state + kStateStep) != kPointsStep)) {
        tail_call_game(kDrawTeamPanels);
        return;
    }
    // Saved r8..r13, fr15, pr and the mark position pointer.
    GuestFrame frame(36);
    if (marks > kMostMarks) marks = kMostMarks;
    if (points > kMostPoints) points = kMostPoints;
    if (call_game<uint32_t>(kClearToScore) != 0 &&
        load<int16_t>(match::MatchContext(context).match_state() + kStateMode) == kClearMode) {
        const uint32_t title = place(kTitleLayer, kTitleX, screen_word() + kClearTitleY, kClearTitle);
        if (title != 0) {
            scale(title, kSpriteAlpha, kTitleFade);
            shift(title, kSpriteY, kTitleRaise);
            scale(title, kSpriteScaleX, kTitleStretchX);
            scale(title, kSpriteScaleY, kTitleStretchY);
        }
        const uint32_t over = place(kTitleOverLayer, kTitleX, screen_word() + kClearTitleY, kClearTitleOver);
        if (over != 0) {
            scale(over, kSpriteAlpha, kOverFade);
            shift(over, kSpriteX, kOverShiftX);
            shift(over, kSpriteY, kOverRaise);
            scale(over, kSpriteScaleX, kOverStretchX);
            scale(over, kSpriteScaleY, kOverStretchY);
        }
    } else {
        place(kTitleLayer, kTitleX, screen_word() + kTitleY, kTitle);
    }

    uint32_t position = kMarkPositions + kMarkRowBytes * static_cast<uint32_t>(marks - 1);
    for (int32_t mark = 0; mark < marks; ++mark, position += kMarkPositionBytes) {
        const uint32_t origin = screen_word();
        place(kMarkLayer, load<int32_t>(position), load<uint32_t>(position + 4) + origin, kMark);
    }

    if (points < 0) {
        for (int32_t x = kNumberX; x > kDashesEndX; --x) {
            uint32_t origin;
            {
                PushedWords pushed{kDash};
                origin = screen_word();
            }
            place(kNumberLayer, x, origin + kNumberY, kDash);
        }
    } else {
        PushedWords frameWord{kDigit};
        const uint32_t y = screen_word() + kNumberY;
        PushedWords coordinates{y, static_cast<uint32_t>(kNumberX)};
        call_game(kDrawNumberRow, 0u, static_cast<uint32_t>(points) & 0xFFFF, kNumberDigits, kNumberLayer);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E928C, hud_draw_match_info, game::hud::draw_match_info)
VS2_GAME_FUNCTION(0x0C0E8EAC, hud_draw_goal_points_panel, game::hud::draw_goal_points_panel)
