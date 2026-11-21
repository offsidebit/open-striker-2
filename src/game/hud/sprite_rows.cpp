// A decorative burst of sprite 17866 on the HUD: twenty steps, each drawing four copies of the sprite at positions
// that move along fixed slopes from a random base point (x in -160..160, y in -120..120), with a fixed alpha ramp, and
// a final larger copy at the base point. The line state of the sprite renderer is set first (1.0 and 640.0). The
// matrix bank is left holding the identity.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSetLineStateA = 0x0C02D3E0;      // gfx_set_line_state_a(value)
constexpr uint32_t kSetLineStateB = 0x0C02D3F0;      // gfx_set_line_state_b(value)
constexpr uint32_t kRandomFloat = 0x0C10AA1C;        // rand_float_abs(): 0..1
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, scale x, scale y, z, alpha)

constexpr uint32_t kSprite = 17866;
constexpr int32_t kSteps = 20;
constexpr uint32_t kFrameBytes = 44 + 36;            // saved registers and the locals

constexpr float kLineStateA = 1.0f, kLineStateB = 640.0f;
constexpr float kXRange = 320.0f, kXOrigin = -160.0f;
constexpr float kYRange = 240.0f, kYOrigin = -120.0f;
constexpr float kDepth = 0x1.00e6aep-9f;             // 0.00196 (the game's value)
constexpr float kAlphaPerStep = 0x1.eb851ep-7f;      // 0.015
constexpr float kFinalAlpha = 0x1.333332p-2f;        // 0.3 (the game's value)
constexpr float kNarrow = 0.75f;

// The factors of one step: the offsets of the four copies and their scales.
constexpr int32_t kRowX = 8, kRowY = 6;              // offsets per step
constexpr float kFirstXShift = 32.0f, kFirstYShift = 24.0f;
constexpr float kSecondXShift = 40.0f;
constexpr float kThirdXShift = 600.0f;
constexpr float kScaleBase = 432.0f, kScalePerStep = 12.0f, kScaleDivisor = 8.0f;
constexpr float kWideBase = 560.0f, kWidePerStep = 16.0f;
constexpr int32_t kLastRowBase = 450;
constexpr int32_t kLastRowPerStep = 6;
constexpr float kEndXShift = 192.0f, kEndYShift = 144.0f, kEndWidth = 32.0f, kEndHeight = 24.0f;

void draw(float x, float y, float scaleX, float scaleY, float alpha) {
    call_game<void>(kDrawSpriteAlpha, kSprite, x, y, scaleX, scaleY, kDepth, alpha);
}

}  // namespace

void hud_draw_sprite_rows() {
    GuestFrame frame(kFrameBytes);
    gfx::vector_unit::load_identity();
    call_game<void>(kSetLineStateA, kLineStateA);
    call_game<void>(kSetLineStateB, kLineStateB);

    const float x0 = call_game<float>(kRandomFloat) * kXRange + kXOrigin;
    const float y0 = call_game<float>(kRandomFloat) * kYRange + kYOrigin;

    for (int32_t step = 0; step < kSteps; ++step) {
        const float stepValue = static_cast<float>(step);
        const float alpha = stepValue * kAlphaPerStep;
        const float height = (kScaleBase - stepValue * kScalePerStep) / kScaleDivisor;
        const float y = static_cast<float>(kRowY * step) + y0 + kFirstYShift;
        const float x = static_cast<float>(kRowX * step) + x0;
        draw(x + kFirstXShift, y, 1.0f, height, alpha);
        const float width = (kWideBase - stepValue * kWidePerStep) / kScaleDivisor;
        draw(x + kSecondXShift, y, width, kNarrow, alpha);
        draw(x0 - static_cast<float>(kRowX * step) + kThirdXShift, y, 1.0f, height, alpha);
        draw(x + kSecondXShift, static_cast<float>(kLastRowBase - kLastRowPerStep * step) + y0, width, kNarrow, alpha);
    }
    draw(x0 + kEndXShift, y0 + kEndYShift, kEndWidth, kEndHeight, kFinalAlpha);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08F3F4, hud_draw_sprite_17866_rows, game::hud::hud_draw_sprite_rows)
