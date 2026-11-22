// Display and rendering-library setup: the small entry points that either record a setting while the Kamui layer is
// not running yet (the pending-configuration flag is 1) or hand it to the Kamui call that applies it.
#include <cstring>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kChangeLatencyModel = 0x0C050400;     // kmChangeLatencyModel(kind, value)
constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;       // pvr_write_reg(register offset, value)

// The configuration lives in the graphics context block (gfx_state.cpp).
const GfxContext context_block(GfxContext::kAddress);

bool configuration_pending() { return context_block.configuration_pending() == 1; }

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

}  // namespace

// Sets the background clear colour (opaque: alpha forced to 0xFF). The register-0x40 writer takes its argument on
// the stack, so the packed colour is placed at the stack pointer the callee sees (and in the slot above it, the
// original's local copy).
void gfx_set_clear_color(uint32_t rgb) {
    constexpr uint32_t kSetRegister0x40 = 0x0C04AF56;
    constexpr uint32_t kOpaque = 0xFF000000;
    constexpr uint32_t kFrameBytes = 12;   // saved pr, the local copy and the pushed argument
    const uint32_t color = rgb | kOpaque;
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], color);
    store<uint32_t>(frame[0], color);
    call_game(kSetRegister0x40);
}

// Forwards `first` to 0C049CFE with a zero second argument.
void gfx_forward_reset(uint32_t first) {
    constexpr uint32_t kTarget = 0x0C049CFE;
    tail_call_game(kTarget, first, 0u);
}

// Latency model 0x20: recorded in the pending configuration (and its "changed" bit set), or applied now.
void gfx_set_latency_default() {
    constexpr uint32_t kLatencyChanged = 0x10;
    constexpr uint32_t kLatencyKind = 1, kDefaultLatency = 0x20, kStateLatencySet = 2;
    if (configuration_pending()) {
        context_block.set_latency(kDefaultLatency);
        context_block.set_change_flags(context_block.change_flags() | kLatencyChanged);
        context_block.set_counter(kStateLatencySet);
        return;
    }
    tail_call_game(kChangeLatencyModel, kLatencyKind, kDefaultLatency);
}

// Latency for display mode 0, 2 or 4 (0x20, 0x22, 0x24; any other mode 0x20), recorded or applied.
void gfx_set_latency_mode(uint32_t mode) {
    constexpr uint32_t kLatencyKind = 1;
    uint32_t latency = 0x20;
    if (mode == 2)
        latency = 0x22;
    else if (mode == 4)
        latency = 0x24;
    if (configuration_pending()) {
        context_block.set_latency(latency);
        return;
    }
    tail_call_game(kChangeLatencyModel, kLatencyKind, latency);
}

// Sets a PVR address word (uncached alias, | 0xA0000000): stored while pending, else passed to 0C04B440.
void gfx_set_pvr_uncached_address(uint32_t address) {
    constexpr uint32_t kUncached = 0xA0000000;
    constexpr uint32_t kApply = 0x0C04B440;
    const uint32_t value = kUncached | address;
    if (configuration_pending()) {
        context_block.set_uncached_address(value);
        return;
    }
    tail_call_game(kApply, value, 0u);
}

// Computes the viewport with the pending-configuration variant or the live one; the arguments pass through.
void gfx_viewport_setup(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kViewportCalcPending = 0x0C026520, kViewportCalcLive = 0x0C025CA0;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr
    GuestFrame frame(kFrameBytes);
    call_game(configuration_pending() ? kViewportCalcPending : kViewportCalcLive, first, second, third, fourth);
}

// Registers one of two callback routines with 0C04A03E: the first for a zero argument, else the second.
void gfx_set_fn_pair(uint32_t selector) {
    constexpr uint32_t kCallbackForZero = 0x0C026AE0, kCallbackOtherwise = 0x0C026B70;
    constexpr uint32_t kRegister = 0x0C04A03E;
    tail_call_game(kRegister, selector == 0 ? kCallbackForZero : kCallbackOtherwise);
}

// kmUseAnotherModifier(1).
void gfx_use_second_modifier() {
    constexpr uint32_t kUseAnotherModifier = 0x0C04B360;
    tail_call_game(kUseAnotherModifier, 1u);
}

// Forwards both arguments to 0C04B5C8.
void gfx_configure_render_hook(uint32_t first, uint32_t second) {
    constexpr uint32_t kTarget = 0x0C04B5C8;
    tail_call_game(kTarget, first, second);
}

// Default control words of the polygon setup block, packed by 0C027C30; the last two words are reset.
void gfx_init_regs() {
    const RegisterShadow control_block(RegisterShadow::kAddress);
    constexpr uint32_t kDefaultWord0 = 0xA2000009, kDefaultWord1 = 0x80000000, kDefaultWord2 = 0x949004C7;
    constexpr uint32_t kPackControlWord = 0x0C027C30;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr
    control_block.set_word_0x00(kDefaultWord0);
    control_block.set_word_0x04(kDefaultWord1);
    control_block.set_word_0x08(kDefaultWord2);
    {
        GuestFrame frame(kFrameBytes);
        call_game(kPackControlWord);
    }
    control_block.set_word_0x10(-1);
    control_block.set_control_argument(0);
}

// Display-mode defaults: the register-0x74 setter gets the caller's argument, then both mode setters get 1.
void gfx_init_modes(uint32_t argument) {
    constexpr uint32_t kSetRegister0x74 = 0x0C04F71C, kSetModeA = 0x0C02BD80, kSetModeB = 0x0C02BDB0;
    constexpr uint32_t kEnabled = 1;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kSetRegister0x74, argument);
        call_game(kSetModeA, kEnabled);
    }
    call_game(kSetModeB, kEnabled);   // a tail call in the original
}

// Writes PVR register 0x74: bit 8 set for a non-negative value (the global sign flag at 0C18ABFC records 1 for a
// negative one), the value's low byte below it. Returns 0.
int32_t pvr_set_reg_0x74_sign(int32_t value) {
    constexpr uint32_t kNegativeFlag = 0x0C18ABFC;
    constexpr uint32_t kRegister = 0x74;
    constexpr uint32_t kFrameBytes = 4;   // saved pr
    store<uint32_t>(kNegativeFlag, value >= 0 ? 0u : 1u);
    const uint32_t nonNegative = 1 - load<uint32_t>(kNegativeFlag);
    const uint32_t word = nonNegative << 8 | (static_cast<uint32_t>(value) & 0xFF);
    GuestFrame frame(kFrameBytes);
    call_game(kPvrWriteRegister, kRegister, word);
    return 0;
}

// Writes the float `value` to PVR register 0x78 with its sign bit cleared. Returns 0.
int32_t pvr_set_reg_0x78(float value) {
    constexpr uint32_t kRegister = 0x78;
    constexpr uint32_t kClearSign = 0x7FFFFFFF;
    constexpr uint32_t kFrameBytes = 8;   // saved pr and the float's stack copy
    GuestFrame frame(kFrameBytes);
    call_game(kPvrWriteRegister, kRegister, float_bits(value) & kClearSign);
    return 0;
}

// Brings up the Kamui hardware layer for video mode 0..2: returns 2 for any other mode, else looks up the mode's
// hardware option, records it and initialises the hardware (returns 0).
int32_t gfx_init_kamui_mode(int32_t mode) {
    constexpr uint32_t kPrepare = 0x0C057584;
    constexpr uint32_t kGetHardwareOption = 0x0C057520;   // kamui_config_lookup(name, fallback, value)
    constexpr uint32_t kOptionName = 0x0C12B1E8, kOptionFallback = 0x0C12B1F0;
    constexpr uint32_t kHardwareOption = 0x0C23A678;
    constexpr uint32_t kInitializeHardware = 0x0C057882;   // kmiInitializeHardware
    constexpr int32_t kLastMode = 2;
    constexpr uint32_t kModeMask = 3;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr
    GuestFrame frame(kFrameBytes);
    call_game(kPrepare);
    if (mode > kLastMode || mode < 0) return 2;
    const uint32_t option =
        call_game<uint32_t>(kGetHardwareOption, kOptionName, kOptionFallback, static_cast<uint32_t>(mode) & kModeMask);
    store<uint32_t>(kHardwareOption, option);
    call_game(kInitializeHardware);   // takes no arguments
    return 0;
}

// Packs `density` into the PVR fog-density format - mantissa byte (the float's top 7 fraction bits with the
// implicit 1) above an exponent byte - and writes it to register 0xB8; returns the packed word. A negative
// exponent is folded into the mantissa as an arithmetic right shift (the SH-4 `shad`, which op_shad models) and
// stored as 0.
uint32_t gfx_float_pack(float density) {
    constexpr uint32_t kSetRegister0xB8 = 0x0C04AE38;
    constexpr int32_t kExponentBias = 127;
    constexpr uint32_t kImplicitOne = 0x80;
    constexpr uint32_t kFrameBytes = 12;   // saved r14, pr and the float's stack copy
    const uint32_t bits = float_bits(density);
    int32_t exponent = (static_cast<int32_t>(bits) >> 23) - kExponentBias;
    uint32_t mantissa = static_cast<uint8_t>(static_cast<uint32_t>(static_cast<int16_t>(bits >> 16)) | kImplicitOne);
    if (exponent < 0) {
        mantissa = op_shad(mantissa, static_cast<uint32_t>(exponent));
        exponent = 0;
    }
    const uint32_t word = mantissa << 8 | static_cast<uint8_t>(exponent);
    GuestFrame frame(kFrameBytes);
    call_game(kSetRegister0xB8, word);
    return word;
}

// Writes the display configuration block to the PVR: nine registers from their configuration words, with bit 0
// of the 0x44 word cleared and bit 3 of the 0xE8 word set.
void ta_config_pvr_regs() {
    struct RegisterWord {
        uint32_t offset, source;
    };
    static constexpr RegisterWord kPlain[] = {
        {0x68, 0x0C23A910},  {0x6C, 0x0C23A914}, {0x5C, 0x0C23A91C}, {0x4C, 0x0C23A920},
        {0x118, 0x0C23A958}, {0xF4, 0x0C23A95C}, {0x48, 0x0C23A928},
    };
    constexpr uint32_t kRegister0x44 = 0x44, kSource0x44 = 0x0C23A924, kClearBit0 = ~1u;
    constexpr uint32_t kRegister0xE8 = 0xE8, kSource0xE8 = 0x0C23A960, kSetBit3 = 0x08;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr
    GuestFrame frame(kFrameBytes);
    for (const RegisterWord& reg : kPlain) call_game(kPvrWriteRegister, reg.offset, load<uint32_t>(reg.source));
    call_game(kPvrWriteRegister, kRegister0x44, load<uint32_t>(kSource0x44) & kClearBit0);
    call_game(kPvrWriteRegister, kRegister0xE8, load<uint32_t>(kSource0xE8) | kSetBit3);
}

// Initialises the graphics state block (0C1AC414..0C1AC46C), builds the 257-entry table of the upper halves of the
// floats i * step (step = 1/128 at 0C1AC46C, re-read per entry; the halfword is taken through a stack copy as in
// the original), allocates and loads the 8-bit, 1024-texel texture at 0C1AC488, and sets the default control
// words (gfx_init_regs).
void gfx_init_tables() {
    constexpr uint32_t kStep = 0x0C1AC46C;
    constexpr float kInitialStep = 0.0078125f;
    constexpr uint32_t kTable = 0x0C1AC4B0;
    constexpr int32_t kTableEntries = 257;
    constexpr uint32_t kTexture = 0x0C1AC488, kTextureSource = 0x0C18A788;
    constexpr uint32_t kTextureFormat = 8, kTextureTexels = 1024, kTextureFlags = 2306;
    constexpr uint32_t kAllocTexture = 0x0C04D28C;   // tex_alloc_by_format(texture, format, texels, flags)
    constexpr uint32_t kLoadTexture = 0x0C04D4DA;    // kmLoadTexture(texture, source, 0, 0)
    constexpr uint32_t kInitRegisters = 0x0C027C80;  // gfx_init_regs
    constexpr uint32_t kFrameBytes = 8;              // saved pr and the float's stack copy
    // Fields of the state block whose meaning is not established, in the original's order.
    store<uint32_t>(0x0C1AC418, 0);
    store<uint32_t>(0x0C1AC41C, 0);
    store<uint32_t>(0x0C1AC428, 0);
    store<int32_t>(0x0C1AC460, -1);
    store<uint16_t>(0x0C1AC45C, 8);
    store<uint32_t>(0x0C1AC420, 8);
    store<uint32_t>(0x0C1AC424, 8);
    store<uint32_t>(0x0C1AC414, 0);
    store<float>(0x0C1AC464, 0.0f);
    store<float>(0x0C1AC468, 1.0f);
    store<float>(kStep, kInitialStep);

    GuestFrame frame(kFrameBytes);
    for (int32_t i = 0; i < kTableEntries; ++i) {
        store<float>(frame[0], static_cast<float>(i) * load<float>(kStep));
        store<int16_t>(kTable + 2 * static_cast<uint32_t>(i), load<int16_t>(frame[2]));
    }
    call_game(kAllocTexture, kTexture, kTextureFormat, kTextureTexels, kTextureFlags);
    call_game(kLoadTexture, kTexture, load<uint32_t>(kTextureSource), 0u, 0u);
    call_game(kInitRegisters);
}

// Records the frame geometry in the display block at 0C20F31C: width (+72) 640, or 320 when neither the hardware
// option 0C23A678 is 1 nor display flag 0x10 is set; height (+76) from the arguments and display flags (below);
// the depth code of `format` (+80: entry `format` of the six-word table at 0C12B24C, or of the current format
// 0C23A680 for 255, divided by 8); and their product (+96). With `custom` = 1 the height is `height` rounded up
// to 32 and is also packed into the pending frame-buffer control word 0C23A924 (bits 16-20: height / 32, bit 22
// set). The table is copied to the stack and indexed there, as in the original (its saved register above it).
void ta_set_frame_geometry(ContextPointer saved, uint32_t format, uint32_t custom, uint32_t height) {
    constexpr uint32_t kHardwareOption = 0x0C23A678, kDisplayFlags = 0x0C23A67C, kCurrentFormat = 0x0C23A680;
    constexpr uint32_t kModeIndex = 0x0C23A68C, kModeHeights = 0x0C23AB34;   // a height per display mode
    constexpr uint32_t kPendingFbControl = 0x0C23A924, kFbControlKeep = 0xFFA0FFFF, kFbControlCustom = 1u << 22;
    constexpr uint32_t kDepthTable = 0x0C12B24C, kDepthTableWords = 6, kCurrentFormatCode = 255;
    const FrameGeometry geometry(FrameGeometry::kAddress);
    constexpr uint32_t kWideFlag = 0x10, kAlign = 31;
    constexpr uint32_t kFrameBytes = 28;   // saved r14 and the table copy
    GuestFrame frame(kFrameBytes);
    for (uint32_t word = 0; word < kDepthTableWords; ++word) {
        store<uint32_t>(frame[4 * word], load<uint32_t>(kDepthTable + 4 * word));
    }
    store<uint32_t>(frame[4 * kDepthTableWords], saved.address);

    const bool wide = load<uint32_t>(kHardwareOption) == 1 || (load<uint32_t>(kDisplayFlags) & kWideFlag) != 0;
    const uint32_t width = wide ? 640 : 320;
    const auto mode_height = [&] { return load<int32_t>(kModeHeights + 4 * load<uint32_t>(kModeIndex)); };
    int32_t frame_height;
    if (custom == 1) {
        const uint32_t aligned = (height + kAlign) & ~kAlign;
        const uint32_t control = load<uint32_t>(kPendingFbControl);
        store<uint32_t>(kPendingFbControl,
                        (control & kFbControlKeep) | kFbControlCustom | ((aligned >> 5) & 0x1F) << 16);
        frame_height = static_cast<int32_t>(aligned);
    } else if (load<uint32_t>(kHardwareOption) == 1) {
        frame_height = 480;
    } else if ((load<uint32_t>(kDisplayFlags) & 0x01) != 1 && (load<uint32_t>(kDisplayFlags) & 0x2C) == 0x20) {
        frame_height = 240;   // (the original also tests a register it has just set to 1)
    } else if ((load<uint32_t>(kDisplayFlags) & 0x20) != 0) {
        frame_height = (load<uint32_t>(kDisplayFlags) & 0x42) == 0x42 ? mode_height() : 480;
    } else if ((load<uint32_t>(kDisplayFlags) & 0x62) == 0x42) {
        frame_height = mode_height() / 2;   // the original's add-carry and arithmetic shift: rounds toward zero
    } else {
        frame_height = 240;
    }

    geometry.set_width(width);
    geometry.set_height(frame_height);
    const uint32_t index = format == kCurrentFormatCode ? load<uint32_t>(kCurrentFormat) : format;
    geometry.set_depth_code(load<uint32_t>(frame[0] + (index << 2)) >> 3);
    const uint32_t product = multiply_32(geometry.height(), geometry.width());
    geometry.set_area(multiply_32(geometry.depth_code(), product));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C026020, gfx_set_clear_color, game::gfx::gfx_set_clear_color)
VS2_GAME_FUNCTION(0x0C0261E0, gfx_forward_reset, game::gfx::gfx_forward_reset)
VS2_GAME_FUNCTION(0x0C026330, gfx_set_latency_default, game::gfx::gfx_set_latency_default)
VS2_GAME_FUNCTION(0x0C0263F0, gfx_set_latency_mode, game::gfx::gfx_set_latency_mode)
VS2_GAME_FUNCTION(0x0C0264C0, gfx_set_pvr_uncached_address, game::gfx::gfx_set_pvr_uncached_address)
VS2_GAME_FUNCTION(0x0C0266A0, gfx_viewport_setup, game::gfx::gfx_viewport_setup)
VS2_GAME_FUNCTION(0x0C026B80, gfx_set_fn_pair, game::gfx::gfx_set_fn_pair)
VS2_GAME_FUNCTION(0x0C026BA0, gfx_use_second_modifier, game::gfx::gfx_use_second_modifier)
VS2_GAME_FUNCTION(0x0C026BF0, gfx_configure_render_hook, game::gfx::gfx_configure_render_hook)
VS2_GAME_FUNCTION(0x0C027C80, gfx_init_regs, game::gfx::gfx_init_regs)
VS2_GAME_FUNCTION(0x0C02BD50, gfx_init_modes, game::gfx::gfx_init_modes)
VS2_GAME_FUNCTION(0x0C04F71C, pvr_set_reg_0x74_sign, game::gfx::pvr_set_reg_0x74_sign)
VS2_GAME_FUNCTION(0x0C04AD3A, pvr_set_reg_0x78, game::gfx::pvr_set_reg_0x78)
VS2_GAME_FUNCTION(0x0C04A18C, gfx_init_kamui_mode, game::gfx::gfx_init_kamui_mode)
VS2_GAME_FUNCTION(0x0C028160, gfx_float_pack, game::gfx::gfx_float_pack)
VS2_GAME_FUNCTION(0x0C04A120, ta_config_pvr_regs, game::gfx::ta_config_pvr_regs)
VS2_GAME_FUNCTION(0x0C027AE0, gfx_init_tables, game::gfx::gfx_init_tables)
VS2_GAME_FUNCTION(0x0C04AB40, ta_set_frame_geometry, game::gfx::ta_set_frame_geometry)
