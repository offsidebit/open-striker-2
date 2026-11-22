// The HUD's display of the options the match mode allows (player_mode_allowed_bits: bit 2 and bit 4), and the
// condition under which the extra prompt for option 1 is shown.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kModeAllowedBits = 0x0C113202;   // player_mode_allowed_bits(bit) -> non-zero when allowed
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
constexpr uint32_t kMatchState = 0x34;              // controller: the match state
constexpr uint32_t kStateFrames = 0x2C;             // match state: s32 frame count

}  // namespace

// hud_option_prompt_shown: 1 when the option-1 prompt applies: the match state's halfword +0x10 is 20, its word +84 and
// the word at 0C25B77C are zero, and the match mode allows option 1. Otherwise 0.
int32_t option_prompt_shown(ContextPointer context) {
    constexpr uint32_t kStatePhase = 0x10, kStateWord84 = 84;
    constexpr int16_t kPromptPhase = 20;
    constexpr uint32_t kWord25B77C = 0x0C25B77C;
    constexpr uint32_t kOption = 1;
    GuestFrame frame(4);    // saved pr
    const auto state = [&] { return load<uint32_t>(context.address + kMatchState); };
    if (load<int16_t>(state() + kStatePhase) != kPromptPhase) return 0;
    if (load<uint32_t>(state() + kStateWord84) != 0) return 0;
    if (load<uint32_t>(kWord25B77C) != 0) return 0;
    return call_game<uint32_t>(kModeAllowedBits, kOption) != 0 ? 1 : 0;
}

// hud_draw_option_marker: the pulsing option marker at x = 216: on grid row 38, or 41 when option 2 is allowed, 6 rows
// lower when option 4 is allowed; sprite 18443 on that row while the option-1 prompt applies, else sprite 18444 one row
// lower. Its opacity follows the match state's frame count over a 60-frame period (|frames % 60 - 30| / 50 + 0.4);
// the draw is a tail call.
void draw_option_marker(ContextPointer context) {
    constexpr uint32_t kPromptShown = 0x0C0EBB76;      // hud_option_prompt_shown()
    constexpr int32_t kRow = 38, kRowWithOption2 = 41, kOption4Rows = 6;
    constexpr uint32_t kOption2 = 2, kOption4 = 4;
    constexpr uint32_t kPromptSprite = 18443, kPlainSprite = 18444;
    constexpr int32_t kRowHeight = 8;
    constexpr float kX = 216.0f;
    constexpr float kDepth = 0x1.00e6aep-9f;            // 0.00196 as the game stores it (0x3B007357)
    constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;
    constexpr float kPulseRange = 50.0f, kPulseFloor = 0x1.999998p-2f;    // 0.4
    uint32_t sprite;
    float y, opacity;
    {
        // Saved r13, fr12..fr15 and pr.
        GuestFrame frame(24);
        int32_t row = kRow;
        if (call_game<uint32_t>(kModeAllowedBits, kOption2) != 0) row = kRowWithOption2;
        if (call_game<uint32_t>(kModeAllowedBits, kOption4) != 0) row += kOption4Rows;
        const bool prompt = call_game<uint32_t>(kPromptShown, context) != 0;
        const int32_t frames = load<int32_t>(load<uint32_t>(context.address + kMatchState) + kStateFrames);
        const float phase = static_cast<float>(game_mod(frames, kPulsePeriod) - kPulseMiddle);
        if (prompt) {
            sprite = kPromptSprite;
        } else {
            sprite = kPlainSprite;
            ++row;
        }
        y = static_cast<float>(row * kRowHeight);
        opacity = std::fabs(phase) / kPulseRange + kPulseFloor;
    }
    tail_call_game(kDrawSpriteScaled, sprite, kX, y, kDepth, opacity);
}

// hud_draw_options_panel: the options panel. Clears the area (0, 40)..(80, 60) of layers 0..3 (each pushed bottom stays
// on the stack until all four are done), then on layer 5: the title (sprites 19455, 19456, 19457 at x 24, 34, 44 while
// the option-1 prompt applies, else 19513 and 19457 at x 27, 39; row 13); from row 34 the option rows - 18596 when
// option 2 is allowed (and the rows below start at 37), then for option 4 sprites 18601 (moved 2 units right),
// 18602 and 18598 one and three rows lower; then the column heads 18573, 18574 (scaled 21 times across) and 18575
// at x 27, 27 + the layout width of sprite 2189 and that plus 21 times the width of sprite 2190. Last, the
// values of 0C2E65B4 (two 3-byte rows, capped at 99) at x 30 and 45: their first bytes on row 35 when option 2 is
// allowed, and for option 4 their second and third bytes on the next two rows.
void draw_options_panel(ContextPointer context) {
    constexpr uint32_t kFreeInRect = 0x0C122D4E;        // sprite_layer_free_in_rect(layer, x0, y0, x1, [stack] y1)
    constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame) -> placed sprite
    constexpr uint32_t kPromptShown = 0x0C0EBB76;       // hud_option_prompt_shown()
    constexpr uint32_t kDrawValue = 0x0C0EBEE4;         // hud_draw_short_value(x, y, value, b): three digits
    constexpr uint32_t kOption2 = 2, kOption4 = 4;
    constexpr uint32_t kClearLeft = 0, kClearTop = 40, kClearRight = 80, kClearBottom = 60;
    constexpr uint32_t kLayer = 5, kTitleRow = 13;
    constexpr uint32_t kFirstRow = 34, kRowAfterOption2 = 37, kOptionX = 36;
    constexpr uint32_t kOption2Sprite = 18596, kOption4Sprites[] = {18601, 18602, 18598};
    constexpr uint32_t kHeadSprites[] = {18573, 18574, 18575};
    constexpr uint32_t kHeadX = 27;
    constexpr uint32_t kHeadEntryA = 0x0C1A5DE6, kHeadEntryB = 0x0C1A5DEC;   // layout entries 2189/2190: +4 width
    constexpr float kOption4Shift = 2.0f, kHeadStretch = 21.0f;
    constexpr uint32_t kPlacedX = 4;
    constexpr uint32_t kValues = 0x0C2E65B4, kValueRowBytes = 3, kValueRows = 2;
    constexpr uint32_t kValueX[kValueRows] = {30, 45};
    constexpr uint32_t kValueY = 35, kValueLargest = 99, kValueB = 5;
    const auto alloc = [&](uint32_t x, uint32_t y, uint32_t frame) {
        return call_game<uint32_t>(kSpriteAlloc, kLayer, x, y, frame);
    };
    const auto value_at = [](uint32_t address) {
        const uint32_t value = load<uint8_t>(address);
        return value > kValueLargest ? kValueLargest : value;
    };
    // Saved r8..r13, pr and 20 bytes of locals (the two value columns among them).
    GuestFrame frame(48);
    {
        PushedWords first{kClearBottom};
        call_game(kFreeInRect, 0u, kClearLeft, kClearTop, kClearRight);
        PushedWords second{kClearBottom};
        call_game(kFreeInRect, 1u, kClearLeft, kClearTop, kClearRight);
        PushedWords third{kClearBottom};
        call_game(kFreeInRect, 2u, kClearLeft, kClearTop, kClearRight);
        PushedWords fourth{kClearBottom};
        call_game(kFreeInRect, 3u, kClearLeft, kClearTop, kClearRight);
    }
    if (call_game<uint32_t>(kPromptShown, context) != 0) {
        alloc(24, kTitleRow, 19455);
        alloc(34, kTitleRow, 19456);
        alloc(44, kTitleRow, 19457);
    } else {
        alloc(27, kTitleRow, 19513);
        alloc(39, kTitleRow, 19457);
    }
    uint32_t row = kFirstRow;
    if (call_game<uint32_t>(kModeAllowedBits, kOption2) != 0) {
        alloc(kOptionX, kFirstRow, kOption2Sprite);
        row = kRowAfterOption2;
    }
    if (call_game<uint32_t>(kModeAllowedBits, kOption4) != 0) {
        const uint32_t placed = alloc(kOptionX, row, kOption4Sprites[0]);
        if (placed != 0) store<float>(placed + kPlacedX, load<float>(placed + kPlacedX) + kOption4Shift);
        row += 1;
        alloc(kOptionX, row, kOption4Sprites[1]);
        row += 2;
        alloc(kOptionX, row, kOption4Sprites[2]);
        row += 3;
    }
    row += 1;
    alloc(kHeadX, row, kHeadSprites[0]);
    const uint32_t middleX = kHeadX + load<uint8_t>(kHeadEntryA + 4);
    const uint32_t middle = alloc(middleX, row, kHeadSprites[1]);
    if (middle != 0) PlacedSprite(middle).set_scale_x(PlacedSprite(middle).scale_x() * kHeadStretch);
    const float stretched = static_cast<float>(static_cast<int32_t>(load<uint8_t>(kHeadEntryB + 4))) * kHeadStretch;
    const uint32_t lastX = op_ftrc(static_cast<float>(static_cast<int32_t>(middleX)) + stretched);
    alloc(lastX, row, kHeadSprites[2]);

    uint32_t valueY = kValueY;
    if (call_game<uint32_t>(kModeAllowedBits, kOption2) != 0) {
        for (uint32_t index = 0; index < kValueRows; ++index) {
            call_game(kDrawValue, kValueX[index], valueY, value_at(kValues + kValueRowBytes * index), kValueB);
        }
        valueY = kValueY + 3;
    }
    if (call_game<uint32_t>(kModeAllowedBits, kOption4) != 0) {
        for (uint32_t index = 0; index < kValueRows; ++index) {
            call_game(kDrawValue, kValueX[index], valueY, value_at(kValues + kValueRowBytes * index + 1), kValueB);
        }
        valueY += 3;
        for (uint32_t index = 0; index < kValueRows; ++index) {
            call_game(kDrawValue, kValueX[index], valueY, value_at(kValues + kValueRowBytes * index + 2), kValueB);
        }
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EBB76, hud_option_prompt_shown, game::hud::option_prompt_shown)
VS2_GAME_FUNCTION(0x0C0EBDD8, hud_draw_option_marker, game::hud::draw_option_marker)
VS2_GAME_FUNCTION(0x0C0EBBB4, hud_draw_options_panel, game::hud::draw_options_panel)
