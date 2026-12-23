// The controller's soft-reset combination: A + B + X + Y held and Start pressed on either port switches
// the game to scene 11 through match_set_phase, closing whatever file the disc device still has open.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "match/functions.h"
#include "sdk/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kDeviceOpenFile = 0x0C021E78; // device function +0x30 (reads no argument) -> open file or 0

// Port records: button masks.
constexpr uint32_t kPortPressed = 12;           // bit 3: Start
constexpr uint32_t kPortHeld = 20;
constexpr uint32_t kComboButtons = 0x606;       // A, B, X and Y
constexpr uint32_t kButtonStart = 0x8;

constexpr uint32_t kDeviceStateByte = 0x0C345FA7;  // u8: device/probe state; the combination is ignored in 2..5
constexpr uint8_t kIgnoredStateFirst = 2, kIgnoredStateLast = 5;
constexpr uint32_t kResetFromMatch = 0x0C345FA5;   // u8: set to 1 when the reset leaves the match scene

// Context words.
constexpr uint32_t kContextState = 52;          // the match state record; s16 +4 is the scene
constexpr uint32_t kContextPressed = 68;        // pressed button masks, 16 bits per port
constexpr uint32_t kStateScene = 4;
constexpr int16_t kResetScene = 11, kSceneMatch = 3;
constexpr int32_t kPortCount = 2;
constexpr uint32_t kBitsPerPort = 16;

int16_t scene(ContextPointer context) {
    return load<int16_t>(load<uint32_t>(context.address + kContextState) + kStateScene);
}

// Scenes in which a reset request is reported as an error instead.
bool reset_forbidden(int16_t value) { return value == 1 || value == 2 || value == 5 || value == 6 || value == 0; }

}  // namespace

// pad_check_soft_reset @0C115578
void check_soft_reset(ContextPointer context) {
    GuestFrame frame(28);   // six registers and pr
    for (int32_t port = 0; port < kPortCount; ++port) {
        const uint32_t pad = call::pad_port_get(port);
        if ((load<uint32_t>(pad + kPortHeld) & kComboButtons) != kComboButtons) continue;
        if ((load<uint32_t>(pad + kPortPressed) & kButtonStart) == 0) continue;

        const uint8_t deviceState = load<uint8_t>(kDeviceStateByte);
        if (deviceState >= kIgnoredStateFirst && deviceState <= kIgnoredStateLast) return;
        if (scene(context) == kResetScene) return;
        if (reset_forbidden(scene(context))) {
            call::fatal_error(0, 0);
            continue;
        }

        const uint32_t pressed = context.address + kContextPressed;
        store<uint32_t>(pressed, load<uint32_t>(pressed) & ~(kButtonStart << (kBitsPerPort * port)));
        const uint32_t file = call_game<uint32_t>(kDeviceOpenFile);
        if (file != 0) {
            call::gdfs_start_request_with_timer_and_wait(file);
            call::gdFsClose(file);
        }
        if (scene(context) == kSceneMatch) store<uint8_t>(kResetFromMatch, 1);
        call::match_set_phase(static_cast<int32_t>(kResetScene));
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C115578, pad_check_soft_reset, game::input::check_soft_reset)
