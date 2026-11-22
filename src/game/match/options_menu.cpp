// The options menu: the cursor (s8 at 0C2DB4A0, moved by menu_cursor.cpp)
// picks a row, and left/right change that row's setting in the saved
// configuration block at 0C2DB4B4, each change with sound effect 293:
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
#include "guest.h"
#include "libc/runtime.h"
#include "pad.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCursor = 0x0C2DB4A0;        // s8: the selected row
constexpr uint32_t kRepeatTimer = 0x0C345FA4;   // s8
constexpr uint32_t kConfig = 0x0C2DB4B4;        // the saved configuration block
constexpr uint32_t kRow0Setting = kConfig + 19;
constexpr uint32_t kRow1Flags = kConfig + 21;
constexpr uint32_t kRow2Setting = kConfig + 18;
constexpr uint32_t kRow3Setting = kConfig + 0;
constexpr uint32_t kRow3Entries = 0x0C1A08F4;   // u32 asset-group entry per row-3 value

constexpr uint32_t kPlaySound = 0x0C11603E;     // snd_play_se_command_2(effect)
constexpr uint32_t kButton4Free = 0x0C1157E0;   // input_button_4_free(pad)
constexpr uint32_t kReleaseEntry = 0x0C0EC5A4;  // asset_group_release_entry(group, entry)
constexpr uint32_t kLoadEntry = 0x0C0EC4C6;     // asset_group_load_entry(group, entry)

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
    // Saved r8..r13, pr and two local words (the pad, then the result).
    GuestFrame frame(36);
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
            call_game(kPlaySound, kChangeSound);
        }
        if (stepping(left)) {
            value = static_cast<uint8_t>(modulo(value + backward));
            call_game(kPlaySound, kChangeSound);
        }
        return value;
    };

    int32_t result = 0;
    switch (load<int8_t>(kCursor)) {
        case 0:
            // Four values: a remainder by masking, with the sign of the dividend as C's %.
            store<uint8_t>(kRow0Setting, adjust(load<uint8_t>(kRow0Setting), 1, 3, [](int32_t v) { return v % 4; }));
            break;
        case 1:
            if (pressed(right | left)) {
                store<uint8_t>(kRow1Flags, static_cast<uint8_t>(load<uint8_t>(kRow1Flags) ^ kRow1Bit));
                call_game(kPlaySound, kChangeSound);
            }
            break;
        case 2:
            store<uint8_t>(kRow2Setting,
                           adjust(load<uint8_t>(kRow2Setting), 1, 2, [](int32_t v) { return game_mod(v, 3); }));
            break;
        case 3: {
            const uint8_t value = adjust(load<uint8_t>(kRow3Setting), 1, 4, [](int32_t v) { return game_mod(v, 5); });
            if (value == load<uint8_t>(kRow3Setting)) break;
            call_game(kReleaseEntry, kRow3Group, load<uint32_t>(kRow3Entries + 4 * load<uint8_t>(kRow3Setting)));
            store<uint8_t>(kRow3Setting, value);
            call_game(kLoadEntry, kRow3Group, load<uint32_t>(kRow3Entries + 4 * load<uint8_t>(kRow3Setting)));
            break;
        }
        default:    // row 4 (and any other value)
            if (call_game<int32_t>(kButton4Free, pad) != 0) {
                result = 1;
                call_game(kPlaySound, kLeaveSoundA);
                call_game(kPlaySound, kLeaveSoundB);
            }
            break;
    }
    return result;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C110218, menu_options_step, game::match::options_menu_step)
