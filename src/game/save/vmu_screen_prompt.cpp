// Overlays of the memory card screen: the button prompt (a row of sprites at the bottom and one or two groups in the
// middle, some of which pulse, chosen by two small selectors) and the scrolling list of cards with its arrows.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kSpriteLayerGetScale = 0x0C122638;  // (layer) -> float
constexpr uint32_t kScreenState = 52;                // u32 of the context: the screen's state record
constexpr uint32_t kStateTimer = 44;                 // word of the state record: frame timer driving the pulse

constexpr int32_t kPulsePeriod = 60;
constexpr int32_t kPulseCentre = 30;
constexpr float kPulseSpan = 50.0f;
constexpr float kPulseBase = 0x1.999998p-2f;         // the game's 0.4 (0x3ECCCCCC)
constexpr float kPulseScale = 0x1.b33332p-1f;        // 0.85 (0x3F599999): scale factor of the pulsing sprites
constexpr float kSteadyScale = 0x1.ccccccp-1f;       // 0.9 (0x3F666666): scale factor of the steady sprites
constexpr float kRowScale = 0x1.999998p-1f;          // 0.8 (0x3F4CCCCC): scale factor of the bottom row
constexpr float kLeft = 256.0f, kRight = 320.0f, kMiddle = 288.0f;
constexpr float kUpperY = 120.0f, kLowerY = 160.0f, kCentreY = 200.0f, kRowY = 424.0f;
constexpr float kOne = 1.0f;

// Sprite ids.
constexpr uint32_t kSpriteUpperLeftPulse = 20642, kSpriteRightPulse = 20639;
constexpr uint32_t kSpriteUpperLeftSteady = 20540, kSpriteRightSteady = 20537;
constexpr uint32_t kSpriteLowerLeftSteady = 20539, kSpriteLowerLeftPulse = 20641;
constexpr uint32_t kSpriteCentreSteady = 20538, kSpriteCentrePulse = 20640;
constexpr uint32_t kSpriteRowFirst = 20522, kSpriteRowSecond = 20523, kSpriteRowThird = 20609;
constexpr uint32_t kSpriteRowFourth = 20569;
constexpr uint32_t kSpriteListTitle = 20519;
constexpr uint32_t kSpriteArrowUp = 20525, kSpriteArrowDown = 20524;

// The card list's state.
constexpr uint32_t kFrameCounter = 0x0C349F38;       // word: frames since the screen opened
constexpr uint32_t kCursor = 0x0C349F22;             // signed byte: the selected card
constexpr uint32_t kCardCount = 0x0C349F23;          // signed byte: number of cards listed
constexpr uint32_t kFirstShown = 0x0C349F29;         // byte: first card of the window of visible rows
constexpr uint32_t kPadPressed = 68;                 // word of the context: pad bits tested for up and down
constexpr uint32_t kUpMask = 0x00100010, kDownMask = 0x00200020;
constexpr uint32_t kSeCursor = 292;
constexpr uint32_t kPlaySe = 0x0C11603E;             // snd_play_se_a(effect)
constexpr uint32_t kListBegin = 0x0C11A9B8;          // (12)
constexpr uint32_t kListWindow = 0x0C0ED0B2;         // (0, 4, 39, 12): called once per frame before the rows
constexpr uint32_t kListRow = 0x0C11956A;            // (sprite 13 + row, row, 7 * row + 17, 0), once per card
constexpr uint32_t kListEnd = 0x0C0ED0E2;            // no arguments, called after the rows
constexpr uint32_t kListHighlight = 0x0C11A624;      // (7 * row + 17) for the selected row
constexpr int32_t kWindowRows = 5;                   // rows visible at once
constexpr int32_t kRowHeight = 7;
constexpr int32_t kFirstRowY = 17;
constexpr int32_t kRowSpriteBase = 13;
constexpr float kBlinkWrap = 4294967296.0f;          // 2^32, added when the unsigned value reads as negative
constexpr float kBlinkHalf = 10.0f, kBlinkTop = 19.0f;
constexpr float kArrowSize = 2.0f, kArrowFactor = 0x1.666666p-1f;   // 0.7 (0x3F333333)
constexpr float kArrowPulseStep = 0x1.999998p-4f;    // 0.1 (0x3DCCCCCC)
constexpr float kArrowX = 40.0f, kArrowUpY = 104.0f, kArrowDownY = 408.0f;

// Draws sprite `id` at (x, y), `size` times its natural size, with the layer-0 scale times `factor` as depth.
void draw_sized(uint32_t id, float x, float y, float size, float factor, float alpha) {
    const float scale = call_game<float>(kSpriteLayerGetScale, 0u);
    call_game<void>(kDrawSpriteAlpha, id, x, y, size, size, scale * factor, alpha);
}

void draw(uint32_t id, float x, float y, float factor, float alpha) { draw_sized(id, x, y, kOne, factor, alpha); }

// The row of four sprites along the bottom of the screen.
void draw_bottom_row() {
    draw(kSpriteRowFirst, 432.0f, kRowY, kRowScale, kOne);
    draw(kSpriteRowSecond, 496.0f, kRowY, kRowScale, kOne);
    draw(kSpriteRowThird, 456.0f, kRowY, kRowScale, kOne);
    draw(kSpriteRowFourth, 520.0f, kRowY, kRowScale, kOne);
}

}  // namespace

// Draws the prompt. `layout` 0 picks the layout with the middle groups, any other value the plain one with only
// the upper sprites; `variant` (0, 1, or other) chooses which sprites of a layout are the pulsing ones. The
// pulse is |timer mod 60 - 30| / 50 + 0.4, with the timer from the screen state at +44 of the context's record
// (`context` is the screen's object). The four sprites of the bottom row always follow.
void vmu_screen_draw_prompt(uint32_t layout, uint32_t variant, ContextPointer context) {
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(40);
    const uint32_t state = load<uint32_t>(context.address + kScreenState);
    const int32_t timer = load<int32_t>(state + kStateTimer);
    const float pulse = std::fabs(static_cast<float>(game_mod(timer, kPulsePeriod) - kPulseCentre)) / kPulseSpan +
                        kPulseBase;
    store<float>(frame[0], pulse);
    const auto pulseAlpha = [&] { return load<float>(frame[0]); };

    if ((layout & 0xFF) == 0) {
        const uint32_t kind = variant & 0xFF;
        if (kind == 0) {
            float scale;
            {
                // The original has the pulse pushed on the stack while the first scale lookup runs.
                GuestFrame pushed(4);
                store<float>(pushed[0], pulse);
                scale = call_game<float>(kSpriteLayerGetScale, 0u);
            }
            call_game<void>(kDrawSpriteAlpha, kSpriteUpperLeftPulse, kLeft, kUpperY, kOne, kOne, scale * kPulseScale,
                            pulseAlpha());
            draw(kSpriteRightPulse, kRight, kUpperY, kPulseScale, pulseAlpha());
            draw(kSpriteLowerLeftSteady, kLeft, kLowerY, kSteadyScale, kOne);
            draw(kSpriteRightSteady, kRight, kLowerY, kSteadyScale, kOne);
            draw(kSpriteCentreSteady, kMiddle, kCentreY, kSteadyScale, kOne);
        } else if (kind == 1) {
            draw(kSpriteUpperLeftSteady, kLeft, kUpperY, kSteadyScale, kOne);
            draw(kSpriteRightSteady, kRight, kUpperY, kSteadyScale, kOne);
            draw(kSpriteLowerLeftPulse, kLeft, kLowerY, kPulseScale, pulseAlpha());
            draw(kSpriteRightPulse, kRight, kLowerY, kPulseScale, pulseAlpha());
            draw(kSpriteCentreSteady, kMiddle, kCentreY, kSteadyScale, kOne);
        } else {
            draw(kSpriteUpperLeftSteady, kLeft, kUpperY, kSteadyScale, kOne);
            draw(kSpriteRightSteady, kRight, kUpperY, kSteadyScale, kOne);
            draw(kSpriteLowerLeftSteady, kLeft, kLowerY, kSteadyScale, kOne);
            draw(kSpriteRightSteady, kRight, kLowerY, kSteadyScale, kOne);
            draw(kSpriteCentrePulse, kMiddle, kCentreY, kPulseScale, pulseAlpha());
        }
    } else {
        const uint32_t kind = variant & 0xFF;
        if (kind == 0) {
            draw(kSpriteUpperLeftPulse, kLeft, kUpperY, kPulseScale, kOne);
            draw(kSpriteRightPulse, kRight, kUpperY, kPulseScale, kOne);
        } else if (kind == 1) {
            draw(kSpriteLowerLeftPulse, kLeft, kUpperY, kPulseScale, kOne);
            draw(kSpriteRightPulse, kRight, kUpperY, kPulseScale, kOne);
        }
    }

    draw_bottom_row();
}

// Draws the scrolling list of cards: the title sprite, the cursor handling (up and down presses move the cursor and
// play a sound), the scroll arrows for lists longer than five cards, the card rows, the highlight and the bottom
// row. The arrows pulse with a triangle wave of the frame counter (0..9..0 over 20 frames).
void vmu_screen_draw_list(ContextPointer context) {
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(48);
    // The counter reads as unsigned, so a value with the top bit set is converted as a negative number and then
    // corrected by 2^32, as the original does.
    float blink = static_cast<float>(static_cast<int32_t>(game_umod(load<uint32_t>(kFrameCounter), 20)));
    if (0.0f > blink) blink += kBlinkWrap;
    if (!(kBlinkHalf > blink)) blink = std::fabs(kBlinkTop - blink);

    draw(kSpriteListTitle, 256.0f, 24.0f, kRowScale, kOne);

    if ((load<uint32_t>(context.address + kPadPressed) & kUpMask) != 0 && load<int8_t>(kCursor) > 0) {
        store<uint8_t>(kCursor, static_cast<uint8_t>(load<int8_t>(kCursor) - 1));
        call_game<void>(kPlaySe, kSeCursor);
    }
    if ((load<uint32_t>(context.address + kPadPressed) & kDownMask) != 0 &&
        load<int8_t>(kCursor) < load<int8_t>(kCardCount) - 1) {
        store<uint8_t>(kCursor, static_cast<uint8_t>(load<int8_t>(kCursor) + 1));
        call_game<void>(kPlaySe, kSeCursor);
    }

    int32_t row;   // the cursor's row within the visible window
    const int32_t cursor = load<int8_t>(kCursor);
    if (load<int8_t>(kCardCount) > kWindowRows) {
        const float arrowAlpha = (blink + kOne) * kArrowPulseStep;
        store<float>(frame[0], arrowAlpha);
        if (cursor - static_cast<int32_t>(load<uint8_t>(kFirstShown)) >= kWindowRows) {
            // The cursor moved below the window: scroll so that it is the last visible row.
            draw_sized(kSpriteArrowUp, kArrowX, kArrowUpY, kArrowSize, kArrowFactor, load<float>(frame[0]));
            store<uint8_t>(kFirstShown, static_cast<uint8_t>(load<int8_t>(kCursor) + 252));
            row = load<int8_t>(kCursor) - load<int8_t>(kFirstShown);
        } else if (load<int8_t>(kFirstShown) != 0) {
            draw_sized(kSpriteArrowUp, kArrowX, kArrowUpY, kArrowSize, kArrowFactor, load<float>(frame[0]));
            row = load<int8_t>(kCursor) - load<int8_t>(kFirstShown);
            if (static_cast<int8_t>(row) < 0) {
                // The cursor moved above the window: scroll up by one.
                store<uint8_t>(kFirstShown, static_cast<uint8_t>(load<int8_t>(kFirstShown) - 1));
                row = 0;
            }
        } else {
            store<uint8_t>(kFirstShown, 0);
            row = cursor;
        }
        const int32_t count = load<int8_t>(kCardCount);
        if (count != static_cast<int32_t>(load<uint8_t>(kFirstShown)) + kWindowRows &&
            count != load<int8_t>(kCursor) + 1) {
            draw_sized(kSpriteArrowDown, kArrowX, kArrowDownY, kArrowSize, kArrowFactor, load<float>(frame[0]));
        }
    } else {
        row = cursor;
    }

    call_game<void>(kListBegin, 12u);
    call_game<void>(kListWindow, 0u, 4u, 39u, 12u);
    for (int32_t i = 0; i < load<int8_t>(kCardCount); ++i) {
        call_game<void>(kListRow, static_cast<uint32_t>(i + kRowSpriteBase), static_cast<uint32_t>(i),
                        static_cast<uint32_t>(i * kRowHeight + kFirstRowY), 0u);
    }
    call_game<void>(kListEnd);
    if (load<int8_t>(kCardCount) != 0) {
        call_game<void>(kListHighlight, static_cast<uint32_t>(static_cast<int8_t>(row) * kRowHeight + kFirstRowY));
    }
    draw_bottom_row();
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11AE5A, vmu_screen_draw_prompt, game::save::vmu_screen_draw_prompt)
VS2_GAME_FUNCTION(0x0C11CF4E, vmu_screen_draw_list, game::save::vmu_screen_draw_list)
