// A vertical menu cursor moved with the pads' up and down buttons.
//
// The cursor is the s8 at 0C2DB4A0. A direction moves it on a fresh press
// while the auto-repeat timer (s8 at 0C345FA4) is still 0, or while the button
// is held and the timer has reached 15; a fresh press at either end wraps it
// around instead. Each move resets the idle-frame counter at 0C1A08EC and
// plays sound effect 292.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "pad.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCursor = 0x0C2DB4A0;        // s8
constexpr uint32_t kRepeatTimer = 0x0C345FA4;   // s8
constexpr uint32_t kIdleFrames = 0x0C1A08EC;    // u32, counted up by the menu
constexpr uint32_t kPlaySound = 0x0C11603E;     // snd_play_se_command_2(effect)
constexpr int32_t kMoveSound = 292;
constexpr int8_t kRepeatFresh = 0, kRepeatReady = 15;

}  // namespace

// menu_cursor_vertical_step: moves the cursor up or down a menu of `count` entries with the
// buttons of the pads selected by `pad_select` + 1 (0: first pad, 1: second,
// 2: either). Up is tried first; the down test sees the cursor after it.
void step_menu_cursor(ContextPointer context, uint32_t pad_select, int32_t count) {
    constexpr uint32_t kUpBit = 4, kDownBit = 5;
    const uint32_t pads = pad_select + 1;
    const uint32_t up = pad_buttons(pads, kUpBit), down = pad_buttons(pads, kDownBit);
    const int32_t last = static_cast<int32_t>(static_cast<uint32_t>(count) - 1);
    const auto pressed = [&](uint32_t mask) { return (load<uint32_t>(context.address + kPressedButtons) & mask) != 0; };
    const auto held = [&](uint32_t mask) { return (load<uint32_t>(context.address + kHeldButtons) & mask) != 0; };
    const auto stepping = [&](uint32_t mask) {
        if (pressed(mask) && load<int8_t>(kRepeatTimer) == kRepeatFresh) return true;
        return held(mask) && load<int8_t>(kRepeatTimer) == kRepeatReady;
    };
    const auto move_to = [](int32_t entry) { store<int8_t>(kCursor, static_cast<int8_t>(entry)); };

    {
        GuestFrame frame(20);    // r11..r13, pr and the saved count
        bool moved = true;
        if (load<int8_t>(kCursor) > 0 && stepping(up)) {
            move_to(load<int8_t>(kCursor) - 1);
        } else if (pressed(up)) {
            move_to(last);
        } else {
            moved = false;
        }
        if (moved) {
            store<uint32_t>(kIdleFrames, 0);
            call_game(kPlaySound, kMoveSound);
        }
        if (!(load<int8_t>(kCursor) >= last) && stepping(down)) {
            move_to(load<int8_t>(kCursor) + 1);
        } else if (pressed(down)) {
            move_to(0);
        } else {
            return;
        }
        store<uint32_t>(kIdleFrames, 0);
    }
    tail_call_game(kPlaySound, kMoveSound);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10DDBA, menu_cursor_vertical_step, game::match::step_menu_cursor)
