// The options menu: the cursor (s8 at 0C2DB4A0, moved by menu_cursor.cpp)
// picks a row, and left/right change that row's setting in the saved
// settings record (save/settings_record.h), each change with sound effect 293:
//
//     row 0   byte +19, cycled through 0..3
//     row 1   byte +21, its bit 5 toggled by a fresh press of either direction
//     row 2   byte +18, cycled through 0..2 (the clock mode, see hud/display.cpp)
//     row 3   byte +0, cycled through 0..4; a change swaps the loaded entry of
//             asset group 46 (entry numbers per value at 0C1A08F4)
//     row 4   button 4 leaves the menu (the step returns 1)
//
// Rows 0, 2 and 3 step on a fresh press while the auto-repeat timer (s8 at
// 0C345FA4) is 0, or while the direction is held and the timer is 15; right is
// applied before left.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "libc/runtime.h"
#include "menu/menu_state.h"
#include "pad.h"
#include "save/settings_record.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kRepeatTimer = 0x0C345FA4;   // s8
constexpr uint32_t kRow3Entries = 0x0C1A08F4;   // u32 asset-group entry per row-3 value

constexpr uint32_t kChangeSound = 293;
constexpr uint32_t kRightBit = 7, kLeftBit = 6;

}  // namespace

// menu_options_step: one frame of the options menu for the pads selected by `pad`
// + 1 (0: first pad, 1: second, 2: either). Returns 1 when button 4 on the
// last row leaves the menu, else 0.
int32_t options_menu_step(ContextPointer context, uint32_t pad) {
    constexpr int8_t kRepeatFresh = 0, kRepeatReady = 15;
    constexpr uint8_t kRow1Bit = 0x20;
    constexpr uint32_t kRow3Group = 46;
    constexpr uint32_t kLeaveSoundA = 282, kLeaveSoundB = 283;
    const uint32_t pads = pad + 1;
    const uint32_t right = pad_buttons(pads, kRightBit), left = pad_buttons(pads, kLeftBit);
    const auto pressed = [&context](uint32_t mask) {
        return (load<uint32_t>(context.address + kPressedButtons) & mask) != 0;
    };
    const auto held = [&context](uint32_t mask) {
        return (load<uint32_t>(context.address + kHeldButtons) & mask) != 0;
    };
    const auto stepping = [&](uint32_t mask) {
        if (pressed(mask) && load<int8_t>(kRepeatTimer) == kRepeatFresh) return true;
        return held(mask) && load<int8_t>(kRepeatTimer) == kRepeatReady;
    };
    // Steps `value` on right by `forward` and on left by `backward`, each reduced by `modulo`, with a sound
    // per step.
    const auto adjust = [&](uint8_t value, int32_t forward, int32_t backward, auto modulo) {
        if (stepping(right)) {
            value = static_cast<uint8_t>(modulo(value + forward));
            call::snd_play_se_command_2(kChangeSound);
        }
        if (stepping(left)) {
            value = static_cast<uint8_t>(modulo(value + backward));
            call::snd_play_se_command_2(kChangeSound);
        }
        return value;
    };

    save::SettingsRecord& settings = save::settings();
    int32_t result = 0;
    switch (menu::state().cursor[0]) {
        case 0:
            // Four values: a remainder by masking, with the sign of the dividend as C's %.
            settings.level = adjust(settings.level, 1, 3, [](int32_t v) { return v % 4; });
            break;
        case 1:
            if (pressed(right | left)) {
                settings.modeSettings[0].flags ^= kRow1Bit;
                call::snd_play_se_command_2(kChangeSound);
            }
            break;
        case 2:
            settings.clockMode = adjust(settings.clockMode, 1, 2, [](int32_t v) { return game_mod(v, 3); });
            break;
        case 3: {
            const uint8_t value = adjust(settings.language, 1, 4, [](int32_t v) { return game_mod(v, 5); });
            if (value == settings.language) break;
            call::asset_group_release_entry(kRow3Group, load<uint32_t>(kRow3Entries + 4 * settings.language));
            settings.language = value;
            call::asset_group_load_entry(kRow3Group, load<uint32_t>(kRow3Entries + 4 * settings.language));
            break;
        }
        default:    // row 4 (and any other value)
            if (call::input_button_4_free(pad) != 0) {
                result = 1;
                call::snd_play_se_command_2(kLeaveSoundA);
                call::snd_play_se_command_2(kLeaveSoundB);
            }
            break;
    }
    return result;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C110218, menu_options_step, game::match::options_menu_step)
