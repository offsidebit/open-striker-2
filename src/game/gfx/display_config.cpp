// Display start-up through the Kamui graphics library: splitting the vertex buffer between the display lists and
// initialising the device with it, and applying the KAMUI display options (display mode, anti-aliasing, dither) to
// the library's display state and the video timing.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// The Kamui system configuration block handed to kmInitDevice (the graphics context block, gfx_state.cpp).
constexpr uint32_t kConfigBlock = 0x0C1AC028;
constexpr uint32_t kVertexBufferBytes = 40;   // word: bytes for all lists together
constexpr uint32_t kListShares = 44;          // five floats: each list's share of the buffer, in percent
constexpr uint32_t kLatencyModel = 92;        // word
constexpr uint32_t kBufferMode = 104;         // word: 3 counts the lists twice in the buffer size
constexpr uint32_t kPunchThroughBytes = 108;  // word: the fifth list's size
constexpr uint32_t kListCount = 5;            // opaque, its modifier, translucent, its modifier, punch-through

}  // namespace

// gfx_init_device_buffers: sets the vertex-buffer split of the Kamui configuration block from the sizes of the
// first four display lists (opaque, opaque modifier, translucent, translucent modifier) and the punch-through size
// at +108, then initialises the device with it (kmInitDevice step ta_init_device; trapa #0x41 when that fails).
// The buffer size is their sum - twice that in buffer mode 3; latency model 32, 34 or 36 leaves out list 0, 2 or 4
// (share 0); for any other model the caller's r13 is taken as the size. Each list's share is its size * 100 / the
// sum. Afterwards a TA command header word (0x00800000) is put at the TA write pointer and, the first time only, the
// built-in texture is loaded (tex_load_builtin). Returns the device status (0 = success).
int32_t gfx_init_device_buffers(int32_t opaque, int32_t opaqueModifier, int32_t translucent,
                                int32_t translucentModifier) {
    constexpr uint32_t kInitDevice = 0x0C0504E0;       // ta_init_device(configuration block) -> status
    constexpr uint32_t kLoadBuiltinTexture = 0x0C0255B0;
    constexpr uint32_t kTaWritePointerVariable = 0x0C1BAF24;
    constexpr uint32_t kTaHeaderCommand = 0x00800000;
    constexpr uint32_t kBuiltinTextureLoaded = 0x0C1AC118;
    constexpr int32_t kBufferModeDouble = 3;
    constexpr uint32_t kModelWithoutList0 = 32, kModelWithoutList2 = 34, kModelWithoutList4 = 36;
    constexpr float kPercent = 100.0f;
    constexpr uint32_t kTrapInitFailed = 0x41, kTrapInitFailedAt = 0x0C026672;
    constexpr uint32_t kFrameBytes = 20;               // r11..r14 and pr
    // Hidden input: the size used for an unknown latency model is whatever the caller left in r13.
    const uint32_t callerSize = g_cpu.r[13];
    GuestFrame frame(kFrameBytes);
    const auto buffer_mode = [] { return load<int32_t>(kConfigBlock + kBufferMode); };
    const auto latency_model = [] { return load<uint32_t>(kConfigBlock + kLatencyModel); };
    const auto set_share = [](uint32_t list, float share) {
        store<float>(kConfigBlock + kListShares + 4 * list, share);
    };

    const bool doubled = buffer_mode() == kBufferModeDouble;
    const uint32_t punchThrough = load<uint32_t>(kConfigBlock + kPunchThroughBytes);
    const uint32_t firstTwo = static_cast<uint32_t>(opaque) + static_cast<uint32_t>(opaqueModifier);
    const uint32_t third = static_cast<uint32_t>(translucent), fourth = static_cast<uint32_t>(translucentModifier);
    uint32_t size = callerSize;
    if (doubled) {
        size = firstTwo + third + fourth + punchThrough;
        size += size;
    } else {
        const uint32_t model = latency_model();
        if (model == kModelWithoutList0) {
            size = static_cast<uint32_t>(opaqueModifier) + third + fourth + punchThrough;
        } else if (model == kModelWithoutList2) {
            size = firstTwo + fourth + punchThrough;
        } else if (latency_model() == kModelWithoutList4) {
            size = firstTwo + third + fourth;
        }
    }
    store<uint32_t>(kConfigBlock + kVertexBufferBytes, size);

    const float scaled[] = {static_cast<float>(opaque) * kPercent, static_cast<float>(opaqueModifier) * kPercent,
                            static_cast<float>(translucent) * kPercent,
                            static_cast<float>(translucentModifier) * kPercent,
                            static_cast<float>(static_cast<int32_t>(punchThrough)) * kPercent};
    if (buffer_mode() == kBufferModeDouble) {
        // Halved as the original does (toward zero), giving back the plain sum.
        const int32_t doubledSize = static_cast<int32_t>(size);
        const float sum = static_cast<float>((doubledSize + (doubledSize < 0 ? 1 : 0)) >> 1);
        for (uint32_t list = 0; list < kListCount; ++list) set_share(list, scaled[list] / sum);
    } else {
        const float sum = static_cast<float>(static_cast<int32_t>(size));
        const uint32_t model = latency_model();
        if (model == kModelWithoutList0) {
            set_share(0, 0.0f);
            for (uint32_t list = 1; list < kListCount; ++list) set_share(list, scaled[list] / sum);
        } else if (model == kModelWithoutList2) {
            set_share(0, scaled[0] / sum);
            set_share(1, scaled[1] / sum);
            set_share(2, 0.0f);
            set_share(3, scaled[3] / sum);
            set_share(4, scaled[4] / sum);
        } else if (latency_model() == kModelWithoutList4) {
            for (uint32_t list = 0; list < kListCount - 1; ++list) set_share(list, scaled[list] / sum);
            set_share(kListCount - 1, 0.0f);
        }
    }

    const int32_t status = call_game<int32_t>(kInitDevice, kConfigBlock);
    if (status != 0) trap(kTrapInitFailed, kTrapInitFailedAt);
    store<uint32_t>(load<uint32_t>(kTaWritePointerVariable), kTaHeaderCommand);
    if (load<uint32_t>(kBuiltinTextureLoaded) == 0) {
        call_game(kLoadBuiltinTexture);
        store<uint32_t>(kBuiltinTextureLoaded, 1);
    }
    return status;
}

// gfx_apply_display_config: applies the KAMUI configuration options DisplayMode, AntiAlias and Dither (each
// defaulting to the matching argument) for pixel format `format` (0, 1, 3, 4 or 5; any other is refused with 1).
// It first resets the TA state, stores the display mode's low bits (0C23A678, the video timing choice) and - for a
// mode with bits 0x42 set - lets the display hook (0C23A8D4) fill a two-word record, whose second word becomes the
// line-count index (0C23A68C, 1 when outside 0..4). Then it records mode, format, dither and anti-alias flags
// (0C23A67C..0C23A688) and works out the screen: 640 x 480 progressive for mode 1, else 640 or 320 pixels wide
// (mode bit 0x10) with 480 lines, or the indexed count of the table at 0C23AB34 for mode bits 0x42, and half as
// many lines for the TA (0C23A97C) unless mode bit 0x20 asks for full frames; scan mode 1 when bit 0 is clear and
// one of 0x2C is set. The video timing is programmed (ta_setup_default_scene, 0C05A744 or 0C05A400 for timing
// choice 1, 0 or 2; another choice makes the result 1), the display parameter block is built
// (pvr_build_display_params) and the PVR configuration registers written (ta_config_pvr_regs). Returns 0 on success.
int32_t gfx_apply_display_config(uint32_t displayModeDefault, int32_t format, uint32_t ditherDefault,
                                 uint32_t antiAliasDefault) {
    constexpr uint32_t kResetState = 0x0C05150E;          // ta_reset_state()
    constexpr uint32_t kConfigValue = 0x0C057520;         // kamui_config_lookup(section, key, default)
    constexpr uint32_t kSectionKamui = 0x0C12B1E8;        // "KAMUI"
    constexpr uint32_t kKeyDisplayMode = 0x0C12B1FC, kKeyAntiAlias = 0x0C12B208, kKeyDither = 0x0C12B214;
    constexpr uint32_t kDisplayHook = 0x0C23A8D4;         // hook(record): fills the record's second word
    constexpr uint32_t kTimingChoice = 0x0C23A678, kTimingChoiceBits = 3;
    constexpr uint32_t kDisplayMode = 0x0C23A67C, kPixelFormat = 0x0C23A680;
    constexpr uint32_t kDitherOn = 0x0C23A684, kAntiAliasOn = 0x0C23A688;
    constexpr uint32_t kLineCountIndex = 0x0C23A68C, kLineCounts = 0x0C23AB34;
    constexpr int32_t kLastLineCountIndex = 4, kDefaultLineCountIndex = 1;
    constexpr uint32_t kTaLines = 0x0C23A97C;
    constexpr uint32_t kCustomLines = 0x42, kWideScreen = 0x10, kFullFrames = 0x20;
    constexpr uint32_t kProgressive = 0x01, kInterlacedBits = 0x2C;
    constexpr uint32_t kModeFixed640x480 = 1;
    // The pixel formats accepted (pvr_build_display_params: 16, 16, 16, 16, 24 and 32 bits for 0..5), in the order
    // the original tests them; 2 is refused.
    constexpr int32_t kAcceptedFormats[] = {5, 4, 3, 1, 0};
    constexpr uint32_t kFullWidth = 640, kHalfWidth = 320;
    constexpr int32_t kLines = 480, kHalfLines = 240;
    constexpr uint32_t kDefaultTiming = 0x0C05AA20;       // ta_setup_default_scene(), timing choice 1
    constexpr uint32_t kTimingChoice0 = 0x0C05A744, kTimingChoice2 = 0x0C05A400;
    constexpr uint32_t kBuildDisplayParams = 0x0C059B20;  // pvr_build_display_params(width, lines, format, scan, ...)
    constexpr uint32_t kConfigPvrRegisters = 0x0C04A120;  // ta_config_pvr_regs()
    constexpr uint32_t kFrameBytes = 52;  // r8..r14, pr and five locals
    GuestFrame frame(kFrameBytes);
    const uint32_t hookRecord = frame[12];

    call_game(kResetState);
    const uint32_t mode = call_game<uint32_t>(kConfigValue, kSectionKamui, kKeyDisplayMode, displayModeDefault);
    const uint32_t antiAlias = call_game<uint32_t>(kConfigValue, kSectionKamui, kKeyAntiAlias, antiAliasDefault);
    const uint32_t dither = call_game<uint32_t>(kConfigValue, kSectionKamui, kKeyDither, ditherDefault);
    store<uint32_t>(kTimingChoice, mode & kTimingChoiceBits);
    if ((mode & kCustomLines) == kCustomLines) {
        store<uint32_t>(hookRecord, mode);
        call_game(load<uint32_t>(kDisplayHook), hookRecord);
        store<uint32_t>(kLineCountIndex, load<uint32_t>(hookRecord + 4));
        if (load<int32_t>(kLineCountIndex) < 0 || load<int32_t>(kLineCountIndex) > kLastLineCountIndex) {
            store<int32_t>(kLineCountIndex, kDefaultLineCountIndex);
        }
    }
    bool formatKnown = false;
    for (const int32_t accepted : kAcceptedFormats) formatKnown = formatKnown || format == accepted;
    const uint32_t antiAliasOn = antiAlias != 0 ? 1 : 0;
    const uint32_t ditherOn = dither != 0 ? 1 : 0;
    if (!formatKnown) return 1;

    store<uint32_t>(kDisplayMode, mode);
    store<int32_t>(kPixelFormat, format);
    store<uint32_t>(kDitherOn, ditherOn);
    store<uint32_t>(kAntiAliasOn, antiAliasOn);
    const auto display_mode = [] { return load<uint32_t>(kDisplayMode); };
    const auto indexed_lines = [] { return load<int32_t>(kLineCounts + 4 * load<uint32_t>(kLineCountIndex)); };
    const auto halved = [](int32_t lines) { return (lines + (lines < 0 ? 1 : 0)) >> 1; };  // toward zero
    uint32_t width = kFullWidth, scan = 0;
    int32_t lines = kLines;
    if (display_mode() == kModeFixed640x480) {
        store<int32_t>(kTaLines, kLines);
    } else {
        if ((display_mode() & kProgressive) != 1 && (display_mode() & kInterlacedBits) != 0) scan = 1;
        width = (display_mode() & kWideScreen) != 0 ? kFullWidth : kHalfWidth;
        if ((display_mode() & kFullFrames) != 0) {
            lines = (display_mode() & kCustomLines) == kCustomLines ? indexed_lines() : kLines;
            store<int32_t>(kTaLines, halved(lines));
        } else {
            lines = (display_mode() & kCustomLines) == kCustomLines ? halved(indexed_lines()) : kHalfLines;
            store<int32_t>(kTaLines, lines);
        }
    }

    int32_t result = 0;
    switch (load<uint32_t>(kTimingChoice)) {
        case 1: call_game(kDefaultTiming); break;
        case 0: call_game(kTimingChoice0); break;
        case 2: call_game(kTimingChoice2); break;
        default: result = 1; break;
    }
    {
        PushedWords pushed({antiAliasOn, ditherOn});  // sixth and fifth arguments
        call_game(kBuildDisplayParams, width, lines, format, scan);
    }
    call_game(kConfigPvrRegisters);
    return result;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C026520, gfx_init_device_buffers, game::gfx::gfx_init_device_buffers)
VS2_GAME_FUNCTION(0x0C04A21C, gfx_apply_display_config, game::gfx::gfx_apply_display_config)
