// Clamping a player's value into the window found by the scan of the nearest candidates on each side.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
// Pulls the player's +116 halfword back into the window given by the scan of the nearest candidates on each side
// (the scan fills +108 and +112): below the slot record's centre value (+100) it may not undershoot +112, from the
// centre up it may not reach +108; an out-of-window value is replaced by the whole bound word.
void player_clamp_scan_window(uint32_t player, ContextPointer context) {
    constexpr uint32_t kScanNearestTwoSides = 0x0C0A43E6;  // (player, reach)
    constexpr uint32_t kPlayerMode = 48, kPlayerOwner = 0, kOwnerSlot = 14, kCtxSlotRecords = 76;
    constexpr uint32_t kPlayerValue = 116, kPlayerLower = 112, kPlayerUpper = 108, kSlotCentre = 100;
    constexpr uint32_t kModeNoReach = 2;
    constexpr uint32_t kFrameBytes = 8;  // saved register and return address
    const float kReach = float_from_bits(0x42200000);  // 40
    const GuestFrame frame(kFrameBytes);
    call_game(kScanNearestTwoSides, player, load<uint32_t>(player + kPlayerMode) == kModeNoReach ? 0.0f : kReach);

    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t slot =
        load<uint32_t>(context.address + kCtxSlotRecords +
                       4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(owner + kOwnerSlot))));
    const int32_t value = load<int16_t>(player + kPlayerValue);
    if (static_cast<int16_t>(value - load<int16_t>(slot + kSlotCentre)) < 0) {
        const int32_t lower = load<int16_t>(player + kPlayerLower);
        if (static_cast<int16_t>(load<int16_t>(player + kPlayerValue) - lower) >= 0) return;
        store<uint32_t>(player + kPlayerValue, load<uint32_t>(player + kPlayerLower));
        return;
    }
    // The upper bound is read as a whole word but only its low halfword takes part in the comparison.
    const uint32_t upper = load<uint32_t>(player + kPlayerUpper);
    if (static_cast<int16_t>(load<int16_t>(player + kPlayerValue) - upper) < 0) return;
    store<uint32_t>(player + kPlayerValue, load<uint32_t>(player + kPlayerUpper));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A4374, player_clamp_scan_window, game::player::player_clamp_scan_window)
