// Choosing the picture the game shows on the VMU screens during a match.
//
// The game-state block around 0C35DEB5 (cleared by match_reset_game_state)
// holds the selected screen, the screen last selected and a few counters and
// flags that restart whenever the selection changes; sub_0c10bff0 then draws
// the selected screen on every VMU with an LCD (it asks vmu_is_lcd_device).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kScreen = 0x0C35DEB5;           // u8: selected screen
constexpr uint32_t kLastScreen = 0x0C35DEB6;       // u8: screen selected last time (0xFF after reset)
constexpr uint32_t kHoldFrames = 0x0C35DEB9;       // u8: frames the current screen is kept in phase 1
constexpr uint32_t kDeviceState = 0x0C345FA7;      // u8: non-zero (a device condition) forces screen 2
constexpr uint32_t kReplayFlag = 0x0C29E16E;       // s8, tested for screen 3

// Restarted on a change of screen.
constexpr uint32_t kByteDEBD = 0x0C35DEBD, kByteDEBB = 0x0C35DEBB, kByteDEBA = 0x0C35DEBA;
constexpr uint32_t kByteDEC2 = 0x0C35DEC2, kByteDEC0 = 0x0C35DEC0;
constexpr uint32_t kWordD8AC = 0x0C35D8AC, kWordD8B0 = 0x0C35D8B0;

constexpr uint32_t kDrawScreen = 0x0C10BFF0;       // sub_0c10bff0(context, screen)

enum Screen : uint8_t {
    kScreenIdle = 0,
    kScreenPlay = 1,
    kScreenDevice = 2,
    kScreenSpecial = 3,
    kScreenEventA = 5,
    kScreenEventB = 6
};

// The screen for phase 3: only sub-mode 2 has screens, chosen by the event
// code (0..20; other codes and sub-modes show the idle screen).
uint8_t event_screen(ContextPointer context, uint8_t subMode, uint8_t event) {
    constexpr uint8_t kSubModeWithEvents = 2;
    constexpr uint32_t kModeRecord = 0x08, kModeWord = 112;
    constexpr int32_t kSpecialMode = 2;
    if (subMode >= 16 || subMode != kSubModeWithEvents) return kScreenIdle;
    if (event >= 21) return kScreenIdle;
    if (event >= 2 && event <= 8) return kScreenEventA;
    if (event == 9) return kScreenEventB;
    if (event == 10 || event == 11) {
        if (load<int8_t>(kReplayFlag) != 0) return kScreenIdle;
        const uint32_t record = load<uint32_t>(context.address + kModeRecord);
        return load<int32_t>(record + kModeWord) == kSpecialMode ? kScreenSpecial : kScreenIdle;
    }
    return kScreenIdle;
}

}  // namespace

// match_vmu_select_screen: selects the VMU screen for match phase `phase`
// (with a sub-mode and an event code for phase 3), restarts the screen's
// state when the selection changed (or while a phase-1 hold is running), and
// draws it. While the device state byte is set, screen 2 is shown without the
// change handling.
void vmu_select_screen(ContextPointer context, uint32_t phase, uint32_t subMode, uint32_t event) {
    if (load<uint8_t>(kDeviceState) >= 1) {
        store<uint8_t>(kScreen, kScreenDevice);
    } else {
        uint8_t screen = kScreenIdle;
        switch (phase & 0xFF) {
            case 0:
            case 4:
            case 9:
            case 8: break;
            case 1:
                // A running hold counts down and shows the idle screen meanwhile.
                if (load<int8_t>(kHoldFrames) != 0) {
                    store<int8_t>(kHoldFrames, static_cast<int8_t>(load<int8_t>(kHoldFrames) - 1));
                } else {
                    screen = kScreenPlay;
                }
                break;
            case 7:
            case 2:
            case 5:
            case 6: screen = kScreenPlay; break;
            case 3: screen = event_screen(context, static_cast<uint8_t>(subMode), static_cast<uint8_t>(event)); break;
            default: break;
        }
        store<uint8_t>(kScreen, screen);

        const bool unchanged = load<int8_t>(kLastScreen) == load<int8_t>(kScreen);
        if (!unchanged || load<int8_t>(kHoldFrames) != 0) {
            store<int8_t>(kLastScreen, load<int8_t>(kScreen));
            store<uint8_t>(kByteDEBD, 0);
            store<uint32_t>(kWordD8AC, 0);
            store<uint32_t>(kWordD8B0, 0);
            store<uint8_t>(kByteDEBB, 1);
            store<uint8_t>(kByteDEBA, 0);
            store<uint8_t>(kByteDEC2, 0);
            store<uint8_t>(kByteDEC0, 1);
        }
    }
    // The original jumps to the drawer after popping its frame.
    tail_call_game(kDrawScreen, context, static_cast<uint32_t>(load<uint8_t>(kScreen)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10AABC, match_vmu_select_screen, game::match::vmu_select_screen)
