// Whether an AI actor should go for the player who owns the ball: the owner must be close, have no free lane of his
// own, and nobody may stand between him and the actor. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;  // player_check_match_owner() (reads only the context)
constexpr uint32_t kKindFlagTest = 0x0C10A056;     // player_kind_flag_test(kind, mask)
constexpr uint32_t kFreeLane =
    0x0C0E33BE;         // ai_point_is_free_lane(player, zone mask): 1 when the player has a free lane
constexpr uint32_t kNearestInLane =
    0x0C0E1936;    // player_nearest_in_lane(side, 1, x0, z0, x1, z1, margin, factor): -2 = none

// Fields of the match context.
constexpr uint32_t kContextState = 8;       // word: match state record; its word at +80 is the ball owner's index
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a player's s8 at +14
constexpr uint32_t kContextPlayers = 196;   // words: the player records

constexpr uint32_t kStateOwner = 80;        // word in the match state record
constexpr uint32_t kTeamFlag = 192;         // s8 in a team record: 1 disables the check
constexpr uint32_t kTeamKind = 176;         // s8 in a team record: kind passed to player_kind_flag_test

// Fields of a player record.
constexpr uint32_t kPlayerIndex = 12;       // s8: the player's own index
constexpr uint32_t kPlayerTeamIndex = 14;   // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr uint32_t kSeekActor = 0;          // word of the AI record: the actor's player record

}  // namespace

// ai_press_owner_target @0C0A3798: returns the ball owner's player record, or 0. The owner qualifies when the actor's team
// record flag (+192) is not 1, the owner is not the actor itself, player_check_match_owner agrees, the owner is within
// 40 units (squared distance <= 1600), his team's kind passes flag test 12, he has no free lane (zone mask 12), and
// player_nearest_in_lane finds nobody in the lane from the owner to the actor (margin 2, factor 1.5).
uint32_t ai_press_owner_target(uint32_t record, ContextPointer context) {
    constexpr int8_t kTeamDisabled = 1;
    constexpr float kMaxDistanceSquared = 1600.0f;
    constexpr uint32_t kKindMask = 12, kZoneMask = 12;
    constexpr int32_t kHasFreeLane = 1;
    constexpr uint32_t kLaneMode = 1;
    constexpr float kLaneMargin = 2.0f;  // built as 1 + 1
    constexpr float kLaneFactor = 1.5f;
    constexpr int32_t kNobody = -2;

    // Two saved registers, the return address and the word that holds the owner's team record.
    GuestFrame frame(16);
    const uint32_t actor = load<uint32_t>(record + kSeekActor);
    const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
    const uint32_t team_record =
        load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
    if (load<int8_t>(team_record + kTeamFlag) == kTeamDisabled) return 0;
    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const int32_t actor_index = load<int8_t>(actor + kPlayerIndex);
    if (load<uint32_t>(state + kStateOwner) == static_cast<uint32_t>(actor_index)) return 0;
    if (call_game<int32_t>(kCheckMatchOwner) == 0) return 0;

    // The owner index is read again: the check above is a call.
    const uint32_t owner_index = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateOwner);
    const uint32_t owner = load<uint32_t>(context.address + kContextPlayers + 4 * owner_index);
    const float dx = load<float>(actor + kPlayerX) - load<float>(owner + kPlayerX);
    const float dz = load<float>(actor + kPlayerZ) - load<float>(owner + kPlayerZ);
    const float distance_squared = dx * dx + dz * dz;  // fmac: dx * dx added to dz * dz
    if (distance_squared > kMaxDistanceSquared) return 0;

    const uint32_t team = Player(owner).team();
    store<uint32_t>(frame[0], team);
    const int32_t kind = load<int8_t>(team + kTeamKind);
    if (call_game<int32_t>(kKindFlagTest, static_cast<uint32_t>(kind), kKindMask) == 0) return 0;
    if (call_game<int32_t>(kFreeLane, owner, kZoneMask) == kHasFreeLane) return 0;

    const int32_t team_arg = load<int8_t>(actor + kPlayerTeamIndex);
    const int32_t blocker =
        call_game<int32_t>(kNearestInLane, static_cast<uint32_t>(team_arg), kLaneMode, load<float>(owner + kPlayerX),
                           load<float>(owner + kPlayerZ), load<float>(actor + kPlayerX), load<float>(actor + kPlayerZ),
                           kLaneMargin, kLaneFactor);
    return blocker == kNobody ? owner : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3798, ai_press_owner_target, game::player::ai_press_owner_target)
