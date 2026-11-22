// One row of the match-settings page: left/right (or either direction, or button 4) on the selected row changes a
// setting of the current match mode (s16 +0x08 of the match state). Most settings live in the 4-byte rows of the
// statistics block from 0C2DB4B5 (+0x15), one per mode modulo 6 (see phase_codes.cpp):
//
//     row 0   button 4 confirms (the step returns 1); in mode 3 or 1 either direction toggles a byte; in mode 5 a
//             button of the first or second pad picks 0 or 1 (the second pad also confirms)
//     row 1   right claims choice byte 0C1A08A8, left releases it (in mode 6 not while 0C1A08A9 is claimed)
//     row 2   the same for 0C1A08A9
//     row 3   column 1, stepped within 0..18 from the phase code
//     row 4   column 2, stepped within 1..34 skipping 4 (or 0..34, skipping 4 in mode 3)
//     row 5   the mode's setting A, 0..4 wrapping (1..4 in mode 6), or toggled between 0 and 4 in mode 3
//     rows 6-8  bits 0, 1 and 2 of column 0, toggled by either direction
//
// Rows 3 to 8 can be locked: a per-row table (0C1A0660) gives, for each of seven mode indices, a fixed value, and only
// -1 leaves the row editable. Rows 3 and 4 auto-repeat a held direction with the counter word at 0C2DB4B0. Every
// change plays sound effect 293.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "pad.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlaySound = 0x0C11603E;         // snd_play_se_command_2(effect)
constexpr uint32_t kButton4Free = 0x0C1157E0;       // input_button_4_free(pad)
constexpr uint32_t kPhaseStatCode = 0x0C113164;     // match_phase_stat_code()
constexpr uint32_t kModeSettingC = 0x0C1131AE;      // match_mode_setting_column2()
constexpr uint32_t kModeSettingA = 0x0C1130EE;      // match_mode_setting_column3()
constexpr uint32_t kStoreModeSettingA =
    0x0C113272; // player_record_phase_value(value): stores what match_mode_setting_column3 reads

constexpr uint32_t kRowLocks = 0x0C1A0660;          // per row: pointer to 7 s8 fixed values by mode index, or 0
constexpr int8_t kUnlocked = -1;
constexpr uint32_t kCursor = 0x0C2DB4A0;            // s8: the selected row of the page
constexpr uint32_t kMode1Toggle = 0x0C2DB4A1;       // u8, row 0 in mode 1
constexpr uint32_t kMode3Toggle = 0x0C2DA62C;       // u8, row 0 in mode 3
constexpr uint32_t kMode5Choice = 0x0C1A08F0;       // u8, row 0 in mode 5
constexpr uint32_t kChoiceA = 0x0C1A08A8;           // s8, row 1
constexpr uint32_t kChoiceB = 0x0C1A08A9;           // s8, row 2
constexpr uint32_t kRepeatCounter = 0x0C2DB4B0;     // u32: frames a direction has been held
constexpr uint32_t kModeRows = 0x0C2DB4C9;          // statistics block +0x15: 4 bytes per mode modulo 6
constexpr uint32_t kFlagsColumn = 0, kRow3Column = 1, kRow4Column = 2;

constexpr uint32_t kMatchState = 0x34;              // controller: pointer to the match state
constexpr uint32_t kStateMode = 0x08;               // match state: s16 match mode
constexpr uint32_t kButtons48 = 0x48;               // controller: u32 button mask (by its use here, released)

constexpr uint32_t kChangeSound = 293;
constexpr uint32_t kRightBit = 7, kLeftBit = 6;
constexpr uint32_t kRepeatStep = 16;                // a held direction steps whenever the counter is 16

// Row 0 in mode 5: a press of either pad's button (bit 2 of its half) while none of its blocking buttons is held.
constexpr uint32_t kFirstPadPick = 0x00000004, kFirstPadBlocking = 0x00000703;
constexpr uint32_t kSecondPadPick = 0x00040000, kSecondPadBlocking = 0x07030000;

}  // namespace

// menu_option_row_change @0C10FA20: `pad` + 1 selects the pads (bit 0: first, bit 1: second), `row` the row. Returns
// 1 when button 4 confirms row 0 (or the second pad picks in mode 5), else 0. The match mode is re-read at every
// test, as the original does; values handled through the setting helpers keep their full register width and are
// compared as signed bytes.
int32_t option_row_change(uint32_t pad, uint32_t row, ContextPointer context) {
    GuestFrame frame(40);    // r8..r13, pr and three local words (pad, fixed value, result)
    const uint32_t controller = context.address;
    const auto mode = [controller] { return load<int16_t>(load<uint32_t>(controller + kMatchState) + kStateMode); };
    const auto pressed = [controller](uint32_t mask) {
        return (load<uint32_t>(controller + kPressedButtons) & mask) != 0;
    };
    const auto held = [controller](uint32_t mask) { return (load<uint32_t>(controller + kHeldButtons) & mask) != 0; };
    const auto released = [controller](uint32_t mask) { return (load<uint32_t>(controller + kButtons48) & mask) != 0; };
    const auto play_change_sound = [] { call_game(kPlaySound, kChangeSound); };
    const auto mode_row = [&mode](uint32_t column) {
        return kModeRows + column + 4 * static_cast<uint32_t>(game_mod(mode(), 6));
    };
    const auto toggle = [](uint32_t address, uint8_t bits) {
        store<uint8_t>(address, static_cast<uint8_t>(load<uint8_t>(address) ^ bits));
    };

    const uint32_t pads = pad + 1;
    const uint32_t right = pad_buttons(pads, kRightBit), left = pad_buttons(pads, kLeftBit);
    const uint32_t either = right | left;

    // A fresh press, or a held direction on the auto-repeat beat.
    const auto stepping = [&](uint32_t mask) {
        if (pressed(mask)) return true;
        return held(mask) && load<uint32_t>(kRepeatCounter) == kRepeatStep;
    };
    // Counts held frames, restarts on a release and, past 16, wraps into 13..16 so that a held direction repeats
    // every fourth frame.
    const auto update_repeat_counter = [&] {
        constexpr uint32_t kWrapMask = 0x0F, kWrapBase = 12;
        if (held(either)) store<uint32_t>(kRepeatCounter, load<uint32_t>(kRepeatCounter) + 1);
        if (released(either)) store<uint32_t>(kRepeatCounter, 0);
        if (load<uint32_t>(kRepeatCounter) > kRepeatStep) {
            store<uint32_t>(kRepeatCounter, (load<uint32_t>(kRepeatCounter) & kWrapMask) + kWrapBase);
        }
    };
    const auto is_byte = [](uint32_t value, int8_t expected) { return static_cast<int8_t>(value) == expected; };
    const auto byte_of = [](uint32_t value) { return static_cast<int8_t>(value); };

    int32_t result = 0;
    const uint32_t locks = load<uint32_t>(kRowLocks + 4 * row);
    const int32_t modeIndex = mode() == 6 ? 6 : game_mod(mode(), 7);
    int8_t fixedValue = locks != 0 ? load<int8_t>(locks + static_cast<uint32_t>(modeIndex)) : kUnlocked;

    switch (row) {
        case 0: {
            if (mode() == 5) {
                if (pressed(kFirstPadPick) && !held(kFirstPadBlocking)) {
                    store<uint8_t>(kMode5Choice, 0);
                    break;
                }
                if (!pressed(kSecondPadPick) || held(kSecondPadBlocking)) break;
                store<uint8_t>(kMode5Choice, 1);
                result = 1;
                break;
            }
            if (call_game<uint32_t>(kButton4Free, pad) != 0) result = 1;
            const int16_t currentMode = mode();
            if (currentMode == 3) {
                if (!pressed(either)) break;
                toggle(kMode3Toggle, 1);
                play_change_sound();
            } else if (currentMode == 1) {
                if (!pressed(either)) break;
                toggle(kMode1Toggle, 1);
                play_change_sound();
            }
            break;
        }

        case 1:
        case 2: {
            const uint32_t own = row == 1 ? kChoiceA : kChoiceB;
            const uint32_t other = row == 1 ? kChoiceB : kChoiceA;
            if (pressed(right) && load<int8_t>(own) == 0 && !(mode() == 6 && load<int8_t>(other) == 1)) {
                store<uint8_t>(own, 1);
                play_change_sound();
            }
            if (!pressed(left) || load<int8_t>(own) != 1) break;
            store<uint8_t>(own, 0);
            play_change_sound();
            break;
        }

        case 3: {
            constexpr int8_t kRepeatFrom = 4, kMaximum = 18;
            if (fixedValue != kUnlocked) break;
            uint32_t value = call_game<uint32_t>(kPhaseStatCode);
            const int8_t initial = byte_of(value);
            if (initial > kRepeatFrom)
                update_repeat_counter();
            else
                store<uint32_t>(kRepeatCounter, 0);
            if (stepping(right) && initial < kMaximum) {
                ++value;
                play_change_sound();
            }
            if (stepping(left) && byte_of(value) > 0) {
                --value;
                play_change_sound();
            }
            store<uint8_t>(mode_row(kRow3Column), static_cast<uint8_t>(value));
            break;
        }

        case 4: {
            // Mode 2, and mode 1 with the page cursor on row 4, edit column 2 of the row of mode modulo 7 here even when
            // the table fixes the value; the stepping then keeps the value at 1 or more.
            constexpr int8_t kRepeatFrom = 5, kMaximum = 34, kSkipped = 4;
            bool editedHere = false;
            uint32_t value = call_game<uint32_t>(kModeSettingC);
            const int16_t currentMode = mode();
            if (currentMode == 2 || (currentMode == 1 && load<int8_t>(kCursor) == 4)) {
                fixedValue = kUnlocked;
                editedHere = true;
                const uint32_t row7 = kModeRows + kRow4Column + 4 * static_cast<uint32_t>(game_mod(mode(), 7));
                value = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row7)));
            }
            if (fixedValue != kUnlocked) break;
            const int8_t initial = byte_of(value);
            if (initial > kRepeatFrom)
                update_repeat_counter();
            else
                store<uint32_t>(kRepeatCounter, 0);
            if (editedHere) {
                if (stepping(right) && initial < kMaximum) {
                    ++value;
                    if (is_byte(value, kSkipped)) ++value;
                    play_change_sound();
                }
                if (stepping(left) && byte_of(value) > 1) {
                    --value;
                    if (is_byte(value, kSkipped)) --value;
                    play_change_sound();
                }
                if (byte_of(value) < 1) value = 1;
            } else {
                if (stepping(right) && initial < kMaximum) {
                    const bool skipsFour = mode() == 3;
                    ++value;
                    if (skipsFour && is_byte(value, kSkipped)) ++value;
                    play_change_sound();
                }
                if (stepping(left) && byte_of(value) > 0) {
                    --value;
                    play_change_sound();
                    if (mode() == 3 && byte_of(value) >= 2 && mode() == 3 && is_byte(value, kSkipped)) --value;
                }
            }
            store<uint8_t>(mode_row(kRow4Column), static_cast<uint8_t>(value));
            break;
        }

        case 5: {
            constexpr int8_t kMaximum = 4;
            if (fixedValue != kUnlocked) break;
            uint32_t value = call_game<uint32_t>(kModeSettingA);
            if (mode() == 3) {
                if (pressed(either)) {
                    value = byte_of(value) == 0 ? 4 : 0;
                    play_change_sound();
                }
            } else {
                if (pressed(right)) {
                    ++value;
                    play_change_sound();
                }
                if (pressed(left)) {
                    --value;
                    play_change_sound();
                }
                const int8_t minimum = mode() == 6 ? 1 : 0;
                if (byte_of(value) > kMaximum) value = static_cast<uint32_t>(minimum);
                if (byte_of(value) < minimum) value = static_cast<uint32_t>(kMaximum);
            }
            call_game(kStoreModeSettingA, value);
            break;
        }

        case 6:
        case 7:
        case 8: {
            if (fixedValue != kUnlocked || !pressed(either)) break;
            const uint8_t bit = static_cast<uint8_t>(1u << (row - 6));
            toggle(mode_row(kFlagsColumn), bit);
            play_change_sound();
            break;
        }

        default: break;
    }
    return result;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10FA20, menu_option_row_change, game::match::option_row_change)
