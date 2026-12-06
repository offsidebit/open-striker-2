// Re-applying the display parameters for a new dither / anti-alias choice (kmSetDisplayMode-style, called from
// 0C026168), and the V-blank wait it shares with gfx_mode_matches_current: both spin until the V-blank counter
// 0C23A9CC (counted up by the interrupt handlers) changes.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kVblankCount = 0x0C23A9CC;

// `mov.l @r,a; loop: mov.l @r,b; cmp/eq b,a; bt loop`: waits for the counter to move past `seen`.
void wait_vblank_change(uint32_t seen, uint32_t loopHead) {
    while (load<uint32_t>(kVblankCount) == seen) loop_back_edge(loopHead);
}

}  // namespace

// gfx_mode_matches_current (misnamed): waits until the V-blank counter changes. Returns nothing (r0 untouched).
void wait_for_vblank() {
    wait_vblank_change(load<uint32_t>(kVblankCount), 0x0C04A180);
}

// gfx_init_frame_display_params: resets the TA state, records the dither and anti-alias flags (0C23A684 /
// 0C23A688, 1 when the argument is not 0), works out the screen from the display mode (0C23A67C: 640 x 480 for
// mode 1, else 640 or 320 wide by mode bit 0x10, 480 or 240 lines by bit 0x20, scan mode 1 when bit 0 is clear and
// one of 0x2C is set), waits for a V-blank, builds the display parameters (pvr_build_display_params, the pixel format
// 0C23A680 and the two flags on the stack), writes the PVR configuration registers (ta_config_pvr_regs, then 0x44 with
// its bit 0 cleared, 0xE8, 0x44 again), soft-resets the TA core, sets the list options from the four sizes at
// 0C23A6C8 (in 128-byte units, the word 0C23A6C4 and 0 on the stack), marks 0C23A904 and waits for another V-blank.
// Returns 0.
int32_t gfx_init_frame_display_params(uint32_t dither, uint32_t antiAlias) {
    constexpr uint32_t kResetTaState = 0x0C05150E;        // ta_reset_state()
    constexpr uint32_t kBuildDisplayParams = 0x0C059B20;  // pvr_build_display_params(width, lines, format, scan, ...)
    constexpr uint32_t kConfigPvrRegisters = 0x0C04A120;  // ta_config_pvr_regs()
    constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;    // pvr_write_reg(offset, value)
    constexpr uint32_t kSoftResetTaCore = 0x0C057160;     // pvr_soft_reset_ta_core()
    constexpr uint32_t kSetListOptions = 0x0C059686;      // ta_set_list_options(four sizes, [word, 0])
    constexpr uint32_t kDefaults = 0x0C12B21C;            // six words copied into the frame (never read back)
    constexpr uint32_t kDisplayMode = 0x0C23A67C, kPixelFormat = 0x0C23A680;
    constexpr uint32_t kDitherOn = 0x0C23A684, kAntiAliasOn = 0x0C23A688;
    constexpr uint32_t kConfigFbCtrl = 0x0C23A924, kConfigE8 = 0x0C23A960;
    constexpr uint32_t kListSizes = 0x0C23A6C8, kListWord = 0x0C23A6C4, kApplied = 0x0C23A904;
    constexpr uint32_t kFbCtrlRegister = 0x44, kRegisterE8 = 0xE8;
    constexpr uint32_t kModeFixed640x480 = 1, kProgressive = 0x01, kInterlacedBits = 0x2C;
    constexpr uint32_t kWideScreen = 0x10, kFullFrames = 0x20;
    constexpr uint32_t kListSizeShift = 7;
    constexpr uint32_t kFrameBytes = 48;   // r12..r14, pr and 32 bytes of locals
    constexpr uint32_t kDefaultWords = 6;
    GuestFrame frame(kFrameBytes);
    // The locals sit below the saved registers: @(0,r15) the dither argument, @(4,r15) the anti-alias argument,
    // @(8,r15) the copy of the six default words.
    const uint32_t locals = frame[0];
    store<uint32_t>(locals, dither);
    store<uint32_t>(locals + 4, antiAlias);
    for (uint32_t i = 0; i < kDefaultWords; ++i) {
        store<uint32_t>(locals + 8 + 4 * i, load<uint32_t>(kDefaults + 4 * i));
    }
    call_game(kResetTaState);
    const uint32_t antiAliasOn = load<uint32_t>(locals + 4) != 0 ? 1 : 0;
    const uint32_t ditherOn = load<uint32_t>(locals) != 0 ? 1 : 0;
    store<uint32_t>(kDitherOn, ditherOn);
    store<uint32_t>(kAntiAliasOn, antiAliasOn);

    const auto display_mode = [] { return load<uint32_t>(kDisplayMode); };
    uint32_t width = 640, lines = 480, scan = 0;
    if (display_mode() != kModeFixed640x480) {
        if ((display_mode() & kProgressive) != 1 && (display_mode() & kInterlacedBits) != 0) scan = 1;
        width = (display_mode() & kWideScreen) != 0 ? 640 : 320;
        lines = (display_mode() & kFullFrames) != 0 ? 480 : 240;
    }
    wait_vblank_change(load<uint32_t>(kVblankCount), 0x0C04A626);
    {
        PushedWords flags({antiAliasOn, ditherOn});   // sixth and fifth arguments, kept until after the list options
        call_game(kBuildDisplayParams, width, lines, load<uint32_t>(kPixelFormat), scan);
        call_game(kConfigPvrRegisters);
        call_game(kPvrWriteRegister, kFbCtrlRegister, load<uint32_t>(kConfigFbCtrl) & ~1u);
        call_game(kPvrWriteRegister, kRegisterE8, load<uint32_t>(kConfigE8));
        call_game(kPvrWriteRegister, kFbCtrlRegister, load<uint32_t>(kConfigFbCtrl));
        call_game(kSoftResetTaCore);
        PushedWords listArguments({0u, load<uint32_t>(kListWord)});   // sixth and fifth arguments
        call_game(kSetListOptions, load<uint32_t>(kListSizes) >> kListSizeShift,
                  load<uint32_t>(kListSizes + 4) >> kListSizeShift, load<uint32_t>(kListSizes + 8) >> kListSizeShift,
                  load<uint32_t>(kListSizes + 12) >> kListSizeShift);
    }
    store<uint32_t>(kApplied, 1);
    wait_vblank_change(load<uint32_t>(kVblankCount), 0x0C04A692);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04A17C, gfx_wait_vblank_change, game::gfx::wait_for_vblank)
VS2_GAME_FUNCTION(0x0C04A520, gfx_init_frame_display_params, game::gfx::gfx_init_frame_display_params)
