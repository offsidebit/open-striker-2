// Waiting for an asset read with the loading animation on screen.
//
// The animation sprite is a film strip of 16 frames side by side. Each frame the strip is drawn twice, centred on
// the 640 x 480 screen: once faintly in full, and over it the current frame alone (a sixteenth of the strip, its
// texture window and position stepped by the animation counter).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kDefaultSprite = 0x0C1AA850;  // word: the animation sprite used for modes 0 and -1 (0: none)
constexpr uint32_t kFrameCounter = 0x0C1AA858;   // float: the animation frame, 0 <= counter < 16
constexpr int32_t kModePlain = -2;               // wait without animation
constexpr int32_t kModeAnimateLarge = 0, kModeAnimate = -1;   // animate with the default sprite

constexpr uint32_t kWaitComplete = 0x0C02144C;   // gdFsWaitCompleteReq(handle) -> result
constexpr uint32_t kGetRect = 0x0C123F3C;        // asset_get_rect(asset) -> rectangle record
constexpr uint32_t kInitInfo = 0x0C1240D8;       // asset_init_info(info): the draw record's defaults
constexpr uint32_t kFillInfo = 0x0C124044;       // asset_fill_info(rectangle, info)
constexpr uint32_t kMemcpy = 0x0C03CDA8;         // memcpy(destination, source, bytes)
constexpr uint32_t kDrawSprite = 0x0C02C858;     // gfx_draw_sprite(info)
constexpr uint32_t kFinishFrame = 0x0C1259A0;    // gfx_flush_and_finish(): ends the frame
constexpr uint32_t kGetStatus = 0x0C021B00;      // file_get_status(handle)
constexpr uint32_t kGetCount = 0x0C021C5C;       // file_get_count(handle) -> the request's count
constexpr int32_t kStatusBusy = 2;

// Asset rectangle record (floats).
constexpr uint32_t kRectWidth = 8, kRectHeight = 12;

// Draw record (asset_init_info / gfx_draw_sprite), 80 bytes.
constexpr uint32_t kInfoBytes = 80;
constexpr uint32_t kInfoX = 4, kInfoY = 8, kInfoDepth = 12;   // floats: draw position
constexpr uint32_t kInfoVisibleX = 16;                        // float: fraction of the width drawn
constexpr uint32_t kInfoWindowLeft = 24, kInfoWindowRight = 32;   // floats: texture window, left and right
constexpr uint32_t kInfoAlpha = 44;                           // float
constexpr uint32_t kInfoWord48 = 48, kInfoWord52 = 52;
constexpr uint32_t kWord48Value = 0xFFFFFFFF, kWord52Value = 1029;

// The original's frame: 172 bytes of locals below fr12..fr15, r10..r14 and the return address.
constexpr uint32_t kFrameBytes = 212;
constexpr uint32_t kWindowStart = 0;     // float: left edge of the strip's texture window
constexpr uint32_t kStepX = 4;           // float: screen width of one animation frame
constexpr uint32_t kBaseX = 8;           // float: left edge of the centred strip
constexpr uint32_t kStripInfo = 12;      // draw record of the faint full strip
constexpr uint32_t kFrameInfo = 92;      // draw record of the current frame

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
    GuestFrame frame(kFrameBytes);
    uint32_t sprite = 0;
    if (mode != kModePlain) {
        if (mode == kModeAnimate || mode == kModeAnimateLarge) {
            sprite = load<uint32_t>(kDefaultSprite);
        } else {
            sprite = static_cast<uint32_t>(mode);
        }
    }
    if (sprite == 0) return call_game<int32_t>(kWaitComplete, handle);

    const uint32_t rect = call_game<uint32_t>(kGetRect, sprite);
    const uint32_t frameInfo = frame[kFrameInfo], stripInfo = frame[kStripInfo];
    call_game(kInitInfo, frameInfo);
    call_game(kFillInfo, rect, frameInfo);
    store<float>(frameInfo + kInfoAlpha, 1.0f);
    store<uint32_t>(frameInfo + kInfoWord48, kWord48Value);
    store<uint32_t>(frameInfo + kInfoWord52, kWord52Value);

    const float baseX = (-load<float>(rect + kRectWidth) + kScreenWidth) / 2.0f;
    store<float>(frame[kBaseX], baseX);
    store<float>(frameInfo + kInfoX, baseX);
    store<float>(frame[kStepX], load<float>(rect + kRectWidth) / kAnimationFrames);
    store<float>(frameInfo + kInfoY, (-load<float>(rect + kRectHeight) + kScreenHeight) / 2.0f);
    store<float>(frameInfo + kInfoDepth, kFrameDepth);
    call_game(kMemcpy, stripInfo, frameInfo, kInfoBytes);
    store<float>(stripInfo + kInfoAlpha, kStripAlpha);
    store<float>(stripInfo + kInfoDepth, kStripDepth);

    // The current frame shows a sixteenth of the strip: its texture window is a sixteenth wide.
    const float windowStart = load<float>(frameInfo + kInfoWindowLeft);
    store<float>(frame[kWindowStart], windowStart);
    const float windowWidth = load<float>(frameInfo + kInfoWindowRight) - windowStart;
    const float visible = load<float>(frameInfo + kInfoVisibleX) / kAnimationFrames;
    const float windowStep = windowWidth / kAnimationFrames;
    store<float>(frameInfo + kInfoVisibleX, visible);
    if (!(kAnimationFrames > load<float>(kFrameCounter))) store<float>(kFrameCounter, 0.0f);

    for (;;) {
        call_game(kFinishFrame);
        const float left = windowStep * load<float>(kFrameCounter) + load<float>(frame[kWindowStart]);
        store<float>(frameInfo + kInfoWindowLeft, left);
        store<float>(frameInfo + kInfoWindowRight, left + windowStep);
        store<float>(frameInfo + kInfoX,
                     load<float>(frame[kStepX]) * load<float>(kFrameCounter) + load<float>(frame[kBaseX]));
        call_game(kDrawSprite, frameInfo);
        call_game(kDrawSprite, stripInfo);
        const float next = load<float>(kFrameCounter) + 1.0f;
        store<float>(kFrameCounter, next);
        if (!(kAnimationFrames > next)) store<float>(kFrameCounter, 0.0f);
        if (call_game<int32_t>(kGetStatus, handle) != kStatusBusy) break;
        loop_back_edge(0x0C123210);
    }
    return call_game<int32_t>(kGetCount, handle);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C1230EC, asset_wait_with_loading_anim, game::engine::wait_with_loading_anim)
