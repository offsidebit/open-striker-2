// Drawing of a 2D asset (a sprite from the asset table) clipped to the screen rectangle: the part of the sprite
// outside the rectangle is cut away on each side, and the texture window and visible fractions of the draw record
// are adjusted to what is left.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kAssetGetRect = 0x0C123F3C;      // (asset) -> the asset's rectangle record
constexpr uint32_t kAssetInitInfo = 0x0C1240D8;     // (info): zeroes the draw record and sets its defaults
constexpr uint32_t kAssetFillInfo = 0x0C124044;     // (asset rectangle, info)
constexpr uint32_t kAssetInfoSetVec3 = 0x0C1240BE;  // (info, x, y, z): the draw position
constexpr uint32_t kAssetInfoSetFields = 0x0C1240CC;  // (info, +40, +48, +52, float +44)
constexpr uint32_t kDrawSprite = 0x0C02C858;        // (info)

// The screen rectangle the sprites are clipped to (floats).
constexpr uint32_t kClipLeft = 0x0C2E4A8C;
constexpr uint32_t kClipRight = 0x0C2E4A90;
constexpr uint32_t kClipTop = 0x0C2E4A94;
constexpr uint32_t kClipBottom = 0x0C2E4A98;

// Fields of the asset rectangle record (floats).
constexpr uint32_t kRectX = 0, kRectY = 4;        // position of the sprite's corner
constexpr uint32_t kRectWidth = 8, kRectHeight = 12;
constexpr uint32_t kRectScaleX = 16, kRectScaleY = 20;

// Frame layout of the original: four locals, the draw record (0x50 bytes) and its fields touched here.
constexpr uint32_t kFrameBytes = 120;               // 6 saved words and 96 bytes of locals
constexpr uint32_t kCutBottom = 0, kAlpha = 4, kCutRight = 8, kDepth = 12;
constexpr uint32_t kInfo = 16;
constexpr uint32_t kInfoVisibleX = 16, kInfoVisibleY = 20;        // draw record: fraction of the sprite kept
constexpr uint32_t kInfoWindow = 24;                              // draw record: four floats, the texture window
constexpr uint32_t kFieldsFirst = 0, kFieldsSecond = 0xFFFFFFFFu, kFieldsThird = 1029;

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
    GuestFrame frame(kFrameBytes);
    store<float>(frame[kDepth], depth);
    store<float>(frame[kAlpha], alpha);
    const uint32_t rect = call_game<uint32_t>(kAssetGetRect, asset);
    const float cutLeft = cut_before(load<float>(kClipLeft), x);
    const float cutTop = cut_before(load<float>(kClipTop), y);
    // The original reads each extent twice (compare, then the cut); both reads see the same value.
    store<float>(frame[kCutRight], cut_after(x, load<float>(rect + kRectWidth), load<float>(kClipRight)));
    store<float>(frame[kCutBottom], cut_after(y, load<float>(rect + kRectHeight), load<float>(kClipBottom)));
    if (0.0f > load<float>(frame[kAlpha])) store<float>(frame[kAlpha], 0.0f);

    const uint32_t info = frame[kInfo];
    call_game<void>(kAssetInitInfo, info);
    call_game<void>(kAssetFillInfo, rect, info);
    call_game<void>(kAssetInfoSetVec3, info, x + cutLeft, y + cutTop, load<float>(frame[kDepth]));
    call_game<void>(kAssetInfoSetFields, info, kFieldsFirst, kFieldsSecond, kFieldsThird, load<float>(frame[kAlpha]));

    const float keptX = -((cutLeft + load<float>(frame[kCutRight])) / load<float>(rect + kRectWidth)) + 1.0f;
    store<float>(info + kInfoVisibleX, load<float>(info + kInfoVisibleX) * keptX);
    const float keptY = -((cutTop + load<float>(frame[kCutBottom])) / load<float>(rect + kRectHeight)) + 1.0f;
    store<float>(info + kInfoVisibleY, load<float>(info + kInfoVisibleY) * keptY);
    if (!(load<float>(info + kInfoVisibleX) > 0.0f)) return;
    if (!(load<float>(info + kInfoVisibleY) > 0.0f)) return;

    const float scaleX = load<float>(rect + kRectScaleX), scaleY = load<float>(rect + kRectScaleY);
    store<float>(info + kInfoWindow, (load<float>(rect + kRectX) + cutLeft) * scaleX);
    store<float>(info + kInfoWindow + 4, (load<float>(rect + kRectY) + cutTop) * scaleY);
    const float right = load<float>(rect + kRectX) + load<float>(rect + kRectWidth) - load<float>(frame[kCutRight]);
    store<float>(info + kInfoWindow + 8, right * scaleX);
    const float bottom = load<float>(rect + kRectY) + load<float>(rect + kRectHeight) - load<float>(frame[kCutBottom]);
    store<float>(info + kInfoWindow + 12, bottom * scaleY);
    call_game<void>(kDrawSprite, info);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0ED414, gfx_draw_asset_clipped, game::gfx::draw_asset_clipped)
