// Small writers of the player's team record and of the player's own attempt counters.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Stores a four-field request in the player's team record (+3328): a word at +496, a float pair at +512/+516 and a
// word at +520.
void player_set_team_request(uint32_t player, uint32_t wordB, uint32_t wordA, float valueA, float valueB) {
    constexpr uint32_t kPlayerTeamRecord = 3328;
    constexpr uint32_t kRequestWordA = 496, kRequestValueA = 512, kRequestValueB = 516, kRequestWordB = 520;
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    store<uint32_t>(team + kRequestWordA, wordA);
    store<float>(team + kRequestValueA, valueA);
    store<float>(team + kRequestValueB, valueB);
    store<uint32_t>(team + kRequestWordB, wordB);
}

// Closes one attempt of a player: its result byte (+123) becomes 1 (when `result` is 1) or 2 and a counter byte
// (+126 plus the kind at +9; on a miss plus the slot index at +8) goes down by one. For result 1 the per-slot tally
// word (+140 plus 4 per slot index at +8) also goes up by one. The target record of the owner's team then gets the
// owner's speed (+52) times the player's planar position (+1136/+1144) at +464/+468, copied to +456/+460 as well.
void player_commit_attempt(uint32_t player, uint32_t result, ContextPointer context) {
    constexpr uint32_t kCtxSlotRecords = 76, kCtxPlayers = 196;
    constexpr uint32_t kPlayerSlot = 8, kPlayerKind = 9, kPlayerResult = 123, kPlayerCounters = 126;
    constexpr uint32_t kPlayerTallies = 140;
    constexpr uint32_t kSlotOwner = 792, kSlotSpeed = 52;
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kTargetX = 464, kTargetZ = 468, kPreviousX = 456, kPreviousZ = 460;
    constexpr uint8_t kResultHit = 1, kResultMiss = 2;
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * load<uint8_t>(player + kPlayerSlot));
    const uint32_t owner = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(slot + kSlotOwner));
    const uint32_t team = load<uint32_t>(owner + kPlayerTeamRecord);

    if (result == 1) {
        store<uint8_t>(player + kPlayerResult, kResultHit);
        const uint32_t counter = player + kPlayerCounters + load<uint8_t>(player + kPlayerKind);
        store<int8_t>(counter, static_cast<int8_t>(load<int8_t>(counter) - 1));
        const uint32_t tally = player + kPlayerTallies + 4 * load<uint8_t>(player + kPlayerSlot);
        store<uint32_t>(tally, load<uint32_t>(tally) + 1);
    } else {
        store<uint8_t>(player + kPlayerResult, kResultMiss);
        // The miss path indexes the counters by the slot byte (+8), not by the kind (+9) as the hit path does.
        const uint32_t counter = player + kPlayerCounters + load<uint8_t>(player + kPlayerSlot);
        store<int8_t>(counter, static_cast<int8_t>(load<int8_t>(counter) - 1));
    }
    store<float>(team + kTargetX, load<float>(slot + kSlotSpeed) * load<float>(owner + kPlayerX));
    store<float>(team + kTargetZ, load<float>(slot + kSlotSpeed) * load<float>(owner + kPlayerZ));
    store<float>(team + kPreviousX, load<float>(team + kTargetX));
    store<float>(team + kPreviousZ, load<float>(team + kTargetZ));
}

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
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * static_cast<uint32_t>(
                                             static_cast<int32_t>(load<int8_t>(owner + kOwnerSlot))));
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

VS2_GAME_FUNCTION(0x0C0B9710, player_set_team_request, game::player::player_set_team_request)
VS2_GAME_FUNCTION(0x0C0F49EA, player_commit_attempt, game::player::player_commit_attempt)
VS2_GAME_FUNCTION(0x0C0A4374, player_clamp_scan_window, game::player::player_clamp_scan_window)
