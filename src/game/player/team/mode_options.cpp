// Which option bits the current game mode allows. The masks are bytes of the game's settings record (0C2DB4B4); the
// mode is the 16-bit word +8 of the match record (context +0x34). Callers ask for single bits (1, 2, 4).
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "save/settings_record.h"

namespace vs2::game::player {

// The bits of `bits` the mode allows. Bits 3..5 (0x38) are always checked against the first mask (+21). Otherwise
// modes 0, 4 and 6 allow nothing and modes 1 and 12 return 1 whatever was asked; modes 5, 7 and 8 use the mask at
// +41, every other mode the mask at +21 + 4 * (mode mod 6).
uint32_t player_mode_allowed_bits(uint32_t bits, ContextPointer context) {
    constexpr uint32_t kModeMasks = save::kSettingsAddress + offsetof(save::SettingsRecord, modeSettings);
    constexpr uint32_t kMaskStride = sizeof(save::ModeSettings);
    constexpr uint32_t kAlwaysFirstMask = 0x38;
    constexpr uint32_t kCtxMatchRecord = 0x34, kMatchMode = 8;  // s16 of the match record
    constexpr int32_t kModeCycle = 6;
    const uint32_t wanted = bits & 0xFF;
    auto mask = [&](uint32_t flags) { return flags & wanted; };
    auto mode = [&] { return load<int16_t>(load<uint32_t>(context.address + kCtxMatchRecord) + kMatchMode); };

    if ((wanted & kAlwaysFirstMask) != 0) return mask(save::settings().modeSettings[0].flags);
    switch (mode()) {
        case 0:
        case 6:
        case 4: return 0;
        case 1:
        case 12: return 1;
        case 5:
        case 7:
        case 8: return mask(save::settings().modeSettings[5].flags);
        default: break;
    }
    // The mode is read again for the cycle.
    const int32_t slot = game_mod(mode(), kModeCycle);
    return mask(load<uint8_t>(kModeMasks + kMaskStride * static_cast<uint32_t>(slot)));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C113202, player_mode_allowed_bits, game::player::player_mode_allowed_bits)
