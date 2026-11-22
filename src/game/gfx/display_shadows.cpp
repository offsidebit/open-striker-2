// Packing a display parameter block (passed by value on the stack) into the shadow words of the PVR's frame buffer
// and video registers, which ta_config_pvr_regs later writes to the hardware.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Shadow words of the PVR registers.
constexpr uint32_t kClipXShadow = 0x0C23A910;        // FB_X_CLIP
constexpr uint32_t kClipYShadow = 0x0C23A914;        // FB_Y_CLIP
constexpr uint32_t kShadow918 = 0x0C23A918;          // three small fields (bits 0-3, 4-8, 9-12)
constexpr uint32_t kReadSizeShadow = 0x0C23A91C;     // FB_R_SIZE
constexpr uint32_t kStrideShadow = 0x0C23A920;       // FB_W_LINESTRIDE
constexpr uint32_t kReadControlShadow = 0x0C23A924;  // FB_R_CTRL
constexpr uint32_t kWriteControlShadow = 0x0C23A928; // FB_W_CTRL
constexpr uint32_t kScaleShadow = 0x0C23A958;        // Y_COEFF
constexpr uint32_t kSpgControlShadow = 0x0C23A95C;   // SPG_CONTROL
constexpr uint32_t kDisplayWidth = 0x0C23A69C, kDisplayHeight = 0x0C23A6A0;
constexpr uint32_t kHeightReduction = 0x0C23A6B0;    // s32 lines taken off the read height when positive

// Display parameter block: byte offsets of its words.
constexpr uint32_t kWidth = 0, kHeight = 4, kModulus = 8, kSpgBit16 = 12, kSpgLow = 16;
constexpr uint32_t kScaleLow = 20, kScaleHigh = 24, kSpgBit18 = 28;
constexpr uint32_t kReadEnable = 32, kLineDouble = 40, kDither = 44, kPackMode = 48, kKValue = 52;
constexpr uint32_t kAlphaThreshold = 56, kDepth = 60, kConcat = 64, kStride = 68;
constexpr uint32_t kField918A = 72, kField918B = 76, kField918C = 80;
constexpr uint32_t kClipXHigh = 84, kClipXLow = 88, kClipYHigh = 92, kClipYLow = 96;
constexpr uint32_t kStripBuffer = 100, kStripSize = 104, kClockDivider = 108, kChromaThreshold = 112;

constexpr uint32_t kClipMask = 2047, kSizeMask = 1023, kStrideMask = 511;

uint32_t word(uint32_t offset) { return stack_argument(offset / 4); }

}  // namespace

// pvr_display_params_to_shadows: the block's words are taken from the caller's stack (the block starts at the first
// stack argument). The read height is reduced by 0C23A6B0 when that is positive.
void display_params_to_shadows() {
    store<uint32_t>(kClipXShadow, (word(kClipXLow) & kClipMask) | (word(kClipXHigh) & kClipMask) << 16);
    store<uint32_t>(kClipYShadow, (word(kClipYLow) & kClipMask) | (word(kClipYHigh) & kClipMask) << 16);
    store<uint32_t>(kShadow918, (word(kField918A) & 15) | (word(kField918B) & 31) << 4 | (word(kField918C) & 15) << 9);
    store<uint32_t>(kDisplayWidth, word(kWidth));
    store<uint32_t>(kDisplayHeight, word(kHeight));
    uint32_t height = word(kHeight);
    if (load<int32_t>(kHeightReduction) > 0) height -= load<uint32_t>(kHeightReduction);
    store<uint32_t>(kReadSizeShadow,
                    (word(kWidth) & kSizeMask) | (height & kSizeMask) << 10 | (word(kModulus) & kSizeMask) << 20);
    store<uint32_t>(kScaleShadow, (word(kScaleLow) & 0xFF) | (word(kScaleHigh) & 0xFF) << 8);
    store<uint32_t>(kSpgControlShadow,
                    (word(kSpgLow) & 0xFFFF) | (word(kSpgBit16) & 1) << 16 | (word(kSpgBit18) & 1) << 18);
    store<uint32_t>(kStrideShadow, word(kStride) & kStrideMask);
    store<uint32_t>(kWriteControlShadow, (word(kPackMode) & 7) | (word(kDither) & 1) << 3 |
                                             (word(kKValue) & 0xFF) << 8 | (word(kAlphaThreshold) & 0xFF) << 16);
    const uint32_t chromaThreshold = stack_argument<uint8_t>(kChromaThreshold / 4);
    store<uint32_t>(kReadControlShadow, (word(kReadEnable) & 1) | (word(kLineDouble) & 1) << 1 |
                                            (word(kDepth) & 3) << 2 | (word(kConcat) & 7) << 4 | chromaThreshold << 8 |
                                            (word(kStripSize) & 31) << 16 | (word(kStripBuffer) & 1) << 22 |
                                            (word(kClockDivider) & 1) << 23);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C059980, pvr_display_params_to_shadows, game::gfx::display_params_to_shadows)
