// Waiting for an asset read with the loading animation on screen.
//
// The animation sprite is a film strip of 16 frames side by side. Each frame the strip is drawn twice, centred on
// the 640 x 480 screen: once faintly in full, and over it the current frame alone (a sixteenth of the strip, its
// texture window and position stepped by the animation counter).
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "sdk/functions.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kDefaultSprite = 0x0C1AA850;  // word: the animation sprite used for modes 0 and -1 (0: none)
constexpr uint32_t kFrameCounter = 0x0C1AA858;   // float: the animation frame, 0 <= counter < 16
constexpr int32_t kModePlain = -2;               // wait without animation
constexpr int32_t kModeAnimateLarge = 0, kModeAnimate = -1;   // animate with the default sprite

constexpr int32_t kStatusBusy = 2;

// Asset rectangle record (floats).
constexpr uint32_t kRectWidth = 8, kRectHeight = 12;

constexpr int32_t kBlendByTranslucency = -1;
constexpr uint32_t kSpriteFlags = 1029;

constexpr float kScreenWidth = 640.0f, kScreenHeight = 480.0f;
constexpr float kAnimationFrames = 16.0f;
constexpr float kFrameDepth = 0.02f;            // 0x3CA3D70A
constexpr float kStripDepth = 0.04f;            // 0x3D23D70A
constexpr float kStripAlpha = 0x1.999998p-5f;   // 0.049999997 (0x3D4CCCCC, one ulp under 0.05f)

}  // namespace

// Waits for the read of request `handle` to finish. With mode -2, or with modes 0 / -1 while no default sprite is
// set, it is a plain gdFsWaitCompleteReq, whose result is returned. Otherwise (mode = the sprite, or the default
// sprite for 0 and -1) the loading animation is drawn each frame while file_get_status reports 2, advancing one
// animation frame per drawn frame; the request's count is returned.
int32_t wait_with_loading_anim(uint32_t handle, int32_t mode) {
    const SavedCalleeSavedFloats savedFloats;
    uint32_t sprite = 0;
    if (mode != kModePlain) {
        if (mode == kModeAnimate || mode == kModeAnimateLarge) {
            sprite = load<uint32_t>(kDefaultSprite);
        } else {
            sprite = static_cast<uint32_t>(mode);
        }
    }
    if (sprite == 0) return call::gdFsWaitCompleteReq(handle);

    const uint32_t rect = call::asset_get_rect(sprite);
    SpriteInfo frameInfo;   // the current animation frame
    call::asset_init_info(frameInfo);
    call::asset_fill_info(rect, frameInfo);
    frameInfo.alpha = 1.0f;
    frameInfo.blendMode = kBlendByTranslucency;
    frameInfo.flags = kSpriteFlags;

    const float baseX = (-load<float>(rect + kRectWidth) + kScreenWidth) / 2.0f;
    frameInfo.x = baseX;
    const float stepX = load<float>(rect + kRectWidth) / kAnimationFrames;
    frameInfo.y = (-load<float>(rect + kRectHeight) + kScreenHeight) / 2.0f;
    frameInfo.depth = kFrameDepth;
    SpriteInfo stripInfo = frameInfo;   // the faint full strip
    stripInfo.alpha = kStripAlpha;
    stripInfo.depth = kStripDepth;

    // The current frame shows a sixteenth of the strip: its texture window is a sixteenth wide.
    const float windowStart = frameInfo.u0;
    const float windowWidth = frameInfo.u1 - windowStart;
    const float visible = frameInfo.scaleX / kAnimationFrames;
    const float windowStep = windowWidth / kAnimationFrames;
    frameInfo.scaleX = visible;
    if (!(kAnimationFrames > load<float>(kFrameCounter))) store<float>(kFrameCounter, 0.0f);

    for (;;) {
        call::gfx_flush_and_finish();
        const float left = windowStep * load<float>(kFrameCounter) + windowStart;
        frameInfo.u0 = left;
        frameInfo.u1 = left + windowStep;
        frameInfo.x = stepX * load<float>(kFrameCounter) + baseX;
        call::gfx_draw_sprite(frameInfo);
        call::gfx_draw_sprite(stripInfo);
        const float next = load<float>(kFrameCounter) + 1.0f;
        store<float>(kFrameCounter, next);
        if (!(kAnimationFrames > next)) store<float>(kFrameCounter, 0.0f);
        if (call::file_get_status(handle) != kStatusBusy) break;
        loop_back_edge(0x0C123210);
    }
    return call::file_get_count(handle);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C1230EC, asset_wait_with_loading_anim, game::engine::wait_with_loading_anim)
