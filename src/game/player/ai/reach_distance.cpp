// A distance an AI record uses when it clamps positions (its caller is sub_0c0a2ed6): a base of 4.758 plus up to
// 16.43 more, scaled from a team float times the caller's value. The meaning of the inputs is not established; they
// are named by offset where needed. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFreeLane = 0x0C0E33BE;   // ai_point_is_free_lane(player, zone mask): 1 when the player has a free lane
constexpr uint32_t kAlertTable = 0x0C2CB0D0; // words, here indexed by the actor's team index

// Fields of the match context.
constexpr uint32_t kContextState = 8;        // word: match state record
constexpr uint32_t kContextTeams = 76;       // words: team records indexed by a player's s8 at +14
constexpr uint32_t kContextPlayers = 196;    // words: the player records

constexpr uint32_t kStateClock = 184;        // word in the match state record
constexpr uint32_t kStateOwner = 80;         // word in the match state record: the ball owner's index
constexpr uint32_t kTeamScale = 52;          // float in a team record

// Fields of the AI record.
constexpr uint32_t kRecordActor = 0;         // word: the actor's player record
constexpr uint32_t kRecordOther = 4;         // word: a second record; its float +148 is tested
constexpr uint32_t kRecordKind = 8;          // u8: 11 skips the computation
constexpr uint32_t kRecordMode = 12;         // u8: 1 and 3 are special
constexpr uint32_t kOtherValue = 148;        // float in the second record

constexpr uint32_t kPlayerTeamIndex = 14;    // s8

}  // namespace

// ai_scaled_reach_distance @0C0A3120: returns 4.758 while the state clock (+184) is below 120, for kind 11, and in mode 1 when the
// ball owner has a free lane (zone mask 3). Otherwise `value` times the actor team's scale (+52) plus 36.07, clamped
// to [0, 76.07] and mapped onto [0, 16.43]; halved when the actor's alert word is set, the mode is not 3 and the
// second record's float +148 exceeds 30; plus 4.758.
float scaled_reach_distance(uint32_t record, float value, ContextPointer context) {
    constexpr int32_t kClockReady = 120;
    constexpr uint8_t kKindSkip = 11;
    constexpr uint8_t kModeOwnerLane = 1, kModeNoHalving = 3;
    constexpr uint32_t kZoneMask = 3;
    constexpr int32_t kHasFreeLane = 1;
    constexpr float kBase = 0x1.308310p+2f;          // game value 4.75799942 (0x40984188)
    constexpr float kOffset = 36.07f;                // 0x421047AE
    constexpr float kLimit = 76.07f;                 // 0x429823D7
    constexpr float kSpan = 16.43f;                  // 0x418370A4
    constexpr float kHalvingThreshold = 30.0f;
    constexpr float kHalf = 0.5f;

    // Three saved registers, a saved float, the return address and the word holding the second record.
    GuestFrame frame(24);
    const uint32_t state = load<uint32_t>(context.address + kContextState);
    if (!(load<int32_t>(state + kStateClock) >= kClockReady)) return kBase;
    if (load<uint8_t>(record + kRecordKind) == kKindSkip) return kBase;

    const uint32_t actor = load<uint32_t>(record + kRecordActor);
    store<uint32_t>(frame[0], load<uint32_t>(record + kRecordOther));
    const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
    const uint8_t mode = load<uint8_t>(record + kRecordMode);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
    if (mode == kModeOwnerLane) {
        const uint32_t owner_index = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateOwner);
        const uint32_t owner = load<uint32_t>(context.address + kContextPlayers + 4 * owner_index);
        if (call_game<int32_t>(kFreeLane, owner, kZoneMask) == kHasFreeLane) return kBase;
    }

    // The original evaluates the fmac up to three times; it gives the same value each time.
    const float scaled = value * load<float>(team + kTeamScale) + kOffset;
    float clamped;
    if (0.0f > scaled) clamped = 0.0f;
    else if (scaled > kLimit) clamped = kLimit;
    else clamped = scaled;

    float distance = clamped / kLimit * kSpan;
    const int32_t actor_index = load<int8_t>(actor + kPlayerTeamIndex);
    if (load<uint32_t>(kAlertTable + 4 * static_cast<uint32_t>(actor_index)) != 0 && mode != kModeNoHalving) {
        const uint32_t other = load<uint32_t>(frame[0]);
        if (load<float>(other + kOtherValue) > kHalvingThreshold) distance *= kHalf;
    }
    return distance + kBase;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3120, ai_scaled_reach_distance, game::player::scaled_reach_distance)
