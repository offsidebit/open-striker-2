// Closing an attempt of a player: result byte, counters and the target record of the owner's team.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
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

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F49EA, player_commit_attempt, game::player::player_commit_attempt)
