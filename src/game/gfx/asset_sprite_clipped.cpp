// Drawing of a 2D asset (a sprite from the asset table) clipped to the screen rectangle: the part of the sprite
// outside the rectangle is cut away on each side, and the texture window and visible fractions of the draw record
// are adjusted to what is left.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// The screen rectangle the sprites are clipped to (floats).
constexpr uint32_t kClipLeft = 0x0C2E4A8C;
constexpr uint32_t kClipRight = 0x0C2E4A90;
constexpr uint32_t kClipTop = 0x0C2E4A94;
constexpr uint32_t kClipBottom = 0x0C2E4A98;

// Fields of the asset rectangle record (floats).
constexpr uint32_t kRectX = 0, kRectY = 4;        // position of the sprite's corner
constexpr uint32_t kRectWidth = 8, kRectHeight = 12;
constexpr uint32_t kRectScaleX = 16, kRectScaleY = 20;

constexpr uint32_t kNoRotation = 0, kSpriteFlags = 1029;
constexpr int32_t kBlendByTranslucency = -1;

// How much of the sprite starts before the clip rectangle's minimum: `minimum - position` when positive, else 0.
float cut_before(float minimum, float position) { return minimum > position ? minimum - position : 0.0f; }

// How much sticks out past the maximum: `position + extent - maximum` when positive, else 0.
float cut_after(float position, float extent, float maximum) {
    return position + extent > maximum ? position + extent - maximum : 0.0f;
}

}  // namespace

// Draws asset `asset` with its corner at (x, y, depth), clipped to the screen rectangle. `alpha` (the float the
// draw record keeps at +44, a fade level judging by the neighbouring draws) is raised to 0 when negative. The cut
// amounts of the four sides reduce the visible fractions the draw record carries (+16, +20) and set its texture
// window (+24..+36); nothing is drawn when no area is left.
void draw_asset_clipped(uint32_t asset, float x, float y, float depth, float alpha) {
    const SavedCalleeSavedFloats savedFloats;
    const uint32_t rect = call::asset_get_rect(asset);
    const float cutLeft = cut_before(load<float>(kClipLeft), x);
    const float cutTop = cut_before(load<float>(kClipTop), y);
    // The original reads each extent twice (compare, then the cut); both reads see the same value.
    const float cutRight = cut_after(x, load<float>(rect + kRectWidth), load<float>(kClipRight));
    const float cutBottom = cut_after(y, load<float>(rect + kRectHeight), load<float>(kClipBottom));
    if (0.0f > alpha) alpha = 0.0f;

    SpriteInfo info;
    call::asset_init_info(info);
    call::asset_fill_info(rect, info);
    call::asset_info_set_vec3(info, x + cutLeft, y + cutTop, depth);
    call::asset_info_set_fields(info, kNoRotation, kBlendByTranslucency, kSpriteFlags, alpha);

    const float keptX = -((cutLeft + cutRight) / load<float>(rect + kRectWidth)) + 1.0f;
    info.scaleX = info.scaleX * keptX;
    const float keptY = -((cutTop + cutBottom) / load<float>(rect + kRectHeight)) + 1.0f;
    info.scaleY = info.scaleY * keptY;
    if (!(info.scaleX > 0.0f)) return;
    if (!(info.scaleY > 0.0f)) return;

    const float scaleX = load<float>(rect + kRectScaleX), scaleY = load<float>(rect + kRectScaleY);
    info.u0 = (load<float>(rect + kRectX) + cutLeft) * scaleX;
    info.v0 = (load<float>(rect + kRectY) + cutTop) * scaleY;
    const float right = load<float>(rect + kRectX) + load<float>(rect + kRectWidth) - cutRight;
    info.u1 = right * scaleX;
    const float bottom = load<float>(rect + kRectY) + load<float>(rect + kRectHeight) - cutBottom;
    info.v1 = bottom * scaleY;
    call::gfx_draw_sprite(info);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0ED414, gfx_draw_asset_clipped, game::gfx::draw_asset_clipped)
