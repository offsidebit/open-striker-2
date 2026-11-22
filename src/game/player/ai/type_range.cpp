// The AI's range flag: whether a player is in range for the kind of object (action) it is working on, and the test
// built on it that asks whether some other player has a lower AI rating. Every player has an AI record (+3328)
// holding a rating that players are compared by (its meaning is not established), an AI code and a state; the
// object a player works on is the entry of the context's object table (+56) selected by the player's object index
// (+68). The context (r14) is the match context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Match context.
constexpr uint32_t kContextWorld = 4;          // word: world record
constexpr uint32_t kContextObjects = 56;       // word: table of object records, one word per object index
constexpr uint32_t kContextTeams = 76;         // words: team records, indexed by a player's team slot
constexpr uint32_t kContextSideRecords = 84;   // words: a second per-team record, same index
constexpr uint32_t kContextPlayers = 196;      // words: the player records, indexed by player number
constexpr int32_t kPlayerCount = 22;

// World record.
constexpr uint32_t kWorldBallOwner = 14504;    // word: number of the player who has the ball
constexpr uint32_t kWorldPlainScan = 14680;    // s8: zero selects the plain rating comparison

// Player record.
constexpr uint32_t kPlayerNumber = 12;         // s8: the player's number, its index in the context's player table
constexpr uint32_t kPlayerTeamSlot = 14;       // s8: index into the context's team and side records
constexpr uint32_t kPlayerAi = 3328;           // word: the player's AI record

// AI record.
constexpr uint32_t kAiCode = 24;               // u8: the AI's current code
constexpr uint32_t kAiWord28 = 28;             // word: 3 puts kind-17 objects in range; meaning not established
constexpr uint32_t kAiRating = 148;            // float compared between players; meaning not established
constexpr uint32_t kAiState = 168;             // u8: AI state; 9 and states below 2 do not count
constexpr uint32_t kAiDistance = 544;          // float: planar distance to the target
constexpr uint32_t kAiNeverInRange = 672;      // s8: 1 means never in range
constexpr uint32_t kAiMode = 766;              // u8: modes 17, 4 and 5 count in the plain comparison
constexpr uint32_t kAiSecondObject = 770;      // u16: object index of the second object of kind-24 actions

// Object record.
constexpr uint32_t kObjectKind = 17;           // u8

// Team record and side record.
constexpr uint32_t kTeamStatus = 740;          // word
constexpr uint32_t kTeamStatusBits = 0xC;      // either bit stops players in a high AI state; meaning not established
constexpr uint32_t kSideEnabled = 23;          // s8: non-zero puts code-8 players in range

// Object kinds.
constexpr uint8_t kKindRangeAlways = 1, kKindRangeAlsoA = 26, kKindRangeAlsoB = 71;
constexpr uint8_t kKindSpeedLimit = 9;         // in range when ai_speed_limit_shortfall says the limit was reached
constexpr uint8_t kKindIdList = 17;            // ids 332..334 only, under conditions
constexpr uint8_t kKindZoneLimit = 23;         // in range when ai_zone_limit_reached says so
constexpr uint8_t kKindTwoObjects = 24;        // decided by the kind of the AI record's second object

// Object indices with their own rule.
constexpr uint16_t kIdBallHolder = 180;        // in range for the ball holder far enough along the action
constexpr uint16_t kIdListFirst = 332, kIdListSecond = 333, kIdListThird = 334;
constexpr uint16_t kIdAlwaysA = 414, kIdAlwaysB = 419, kIdAlwaysC = 432, kIdAlwaysD = 443, kIdAlwaysE = 460;

constexpr uint8_t kAiCodeRangeA = 1, kAiCodeRangeB = 2;   // kind 17: these codes put the player in range
constexpr uint32_t kAiWord28InRange = 3;
constexpr uint8_t kAiCodeSideRule = 8;         // other kinds: only this code, and then the side record decides
constexpr uint8_t kAiStateExcluded = 9, kAiStateMin = 2, kAiStateStatusMax = 2;
constexpr uint8_t kAiModeA = 17, kAiModeB = 4, kAiModeC = 5;
constexpr int8_t kEventEntryInRange = 7;       // first byte of the player's event list A entry

constexpr float kBallHolderDistance = 36.0f;   // 0x42100000
constexpr float kIdListMinDistance = 10.0f;    // 0x41200000
constexpr float kTargetNear = 1.0f;            // 0x3F800000 (fldi1)

constexpr uint32_t kZoneLimitReached = 0x0C06811C;     // ai_zone_limit_reached(player, &out) -> 1 when reached
constexpr uint32_t kSpeedLimitShortfall = 0x0C06821A;  // ai_speed_limit_shortfall(player, &out) -> 1 when reached
constexpr uint32_t kPlayerListScanA = 0x0C0E51EA;      // player_list_scan_a(number) -> first byte of its entry
constexpr uint32_t kTypeRangeFlag = 0x0C067F9C;        // ai_type_range_flag below

// ai_type_range_flag's frame: r13, r12, pr and 12 bytes of locals; the two limit tests write their (unused) second
// result to locals +4 and +0, and the second object's address is kept at +8.
constexpr uint32_t kRangeFrameBytes = 24;
constexpr uint32_t kLocalSpeedOut = 0, kLocalZoneOut = 4, kLocalSecondObject = 8;

// ai_other_player_lower_profile's frame: r13..r9, fr15 and pr.
constexpr uint32_t kLowerProfileFrameBytes = 28;

uint32_t object_record(ContextPointer context, uint32_t objectIndex) {
    return load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * objectIndex);
}

}  // namespace

// ai_type_range_flag @0C067F9C: 1 when `player` is in range for the kind of its current object, else 0 (the two
// limit kinds return their test's result). The rules, in the original's order: an AI record marked "never" is out;
// kinds 23 and 9 ask their limit test; object 180 is in range for the ball holder beyond 36; kind 17 needs ids
// 332..334, a distance of at least 10 and AI code 1 or 2 (or word +28 == 3); kind 24 is in range unless its second
// object is of kind 23, then only with event entry 7; kinds 1, 26, 24, 71 and five object ids always are; anything
// else needs AI code 8 and a non-zero flag in its team's side record.
int32_t type_range_flag(uint32_t player, ContextPointer context) {
    GuestFrame frame(kRangeFrameBytes);
    const Player record(player);
    const uint16_t objectIndex = record.id();
    const uint8_t kind = load<uint8_t>(object_record(context, objectIndex) + kObjectKind);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const float distance = record.float_0x4a0();
    // The original loads the distance into the first float argument register on every path and leaves it there:
    // callers further up the AI pipeline pass that register on (ai_action_weight returns it as a weight).
    g_cpu.fr.f[4] = distance;

    if (load<int8_t>(ai + kAiNeverInRange) == 1) return 0;
    if (kind == kKindZoneLimit) return call_game<int32_t>(kZoneLimitReached, player, frame[kLocalZoneOut]);
    if (kind == kKindSpeedLimit) return call_game<int32_t>(kSpeedLimitShortfall, player, frame[kLocalSpeedOut]);

    if (objectIndex == kIdBallHolder) {
        const uint32_t owner = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBallOwner);
        if (owner == signed_index(load<int8_t>(player + kPlayerNumber)) && distance > kBallHolderDistance) return 1;
    }

    if (kind == kKindIdList) {
        if (objectIndex != kIdListFirst && objectIndex != kIdListSecond && objectIndex != kIdListThird) return 0;
        if (kIdListMinDistance > distance) return 0;
        // The code byte is read once per comparison, as in the original.
        if (load<uint8_t>(ai + kAiCode) == kAiCodeRangeA) return 1;
        if (load<uint8_t>(ai + kAiCode) == kAiCodeRangeB) return 1;
        return load<uint32_t>(ai + kAiWord28) == kAiWord28InRange ? 1 : 0;
    }

    if (kind == kKindTwoObjects) {
        const uint32_t second = object_record(context, load<uint16_t>(ai + kAiSecondObject));
        store<uint32_t>(frame[kLocalSecondObject], second);
        if (load<uint8_t>(second + kObjectKind) != kKindZoneLimit) return 1;
        const uint32_t number = signed_index(load<int8_t>(player + kPlayerNumber));
        const uint32_t entry = call_game<uint32_t>(kPlayerListScanA, number);
        return static_cast<int8_t>(entry) == kEventEntryInRange ? 1 : 0;
    }

    // Kind 24 cannot reach this point; the original tests it again here all the same.
    if (kind == kKindRangeAlways || kind == kKindRangeAlsoA || kind == kKindTwoObjects || kind == kKindRangeAlsoB) {
        return 1;
    }
    if (objectIndex == kIdAlwaysA || objectIndex == kIdAlwaysB || objectIndex == kIdAlwaysC ||
        objectIndex == kIdAlwaysD || objectIndex == kIdAlwaysE) {
        return 1;
    }
    if (load<uint8_t>(ai + kAiCode) != kAiCodeSideRule) return 0;
    const uint32_t teamSlot = signed_index(load<int8_t>(player + kPlayerTeamSlot));
    const uint32_t side = load<uint32_t>(context.address + kContextSideRecords + 4 * teamSlot);
    return load<int8_t>(side + kSideEnabled) != 0 ? 1 : 0;
}

// ai_other_player_lower_profile @0C05BA00: 1 when another player has a lower AI rating than `player` and qualifies,
// else 0. With the world's plain-scan byte zero, any other player in AI mode 17, 4 or 5 with a lower rating counts.
// Otherwise a player whose team has a status bit 0xC set and whose own AI state is above 2 never yields; and the
// other player must have a lower rating, an AI state of 2 or more other than 9, a target distance below 1 and be in
// range for its object (ai_type_range_flag).
int32_t other_player_lower_profile(uint32_t player, ContextPointer context) {
    GuestFrame frame(kLowerProfileFrameBytes);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const float rating = load<float>(ai + kAiRating);
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const auto ai_of = [&](int32_t number) {
        return load<uint32_t>(load<uint32_t>(context.address + kContextPlayers + 4 * number) + kPlayerAi);
    };

    if (load<int8_t>(world + kWorldPlainScan) == 0) {
        for (int32_t number = 0; number < kPlayerCount; ++number) {
            if (load<int8_t>(player + kPlayerNumber) == number) continue;
            const uint32_t otherAi = ai_of(number);
            const uint8_t mode = load<uint8_t>(otherAi + kAiMode);
            if ((mode == kAiModeA || mode == kAiModeB || mode == kAiModeC) &&
                rating > load<float>(otherAi + kAiRating)) {
                return 1;
            }
        }
        return 0;
    }

    const uint32_t team =
        load<uint32_t>(context.address + kContextTeams + 4 * signed_index(load<int8_t>(player + kPlayerTeamSlot)));
    if ((load<uint32_t>(team + kTeamStatus) & kTeamStatusBits) != 0 &&
        load<uint8_t>(ai + kAiState) > kAiStateStatusMax) {
        return 0;
    }
    for (int32_t number = 0; number < kPlayerCount; ++number) {
        if (load<int8_t>(player + kPlayerNumber) == number) continue;
        const uint32_t other = load<uint32_t>(context.address + kContextPlayers + 4 * number);
        const uint32_t otherAi = load<uint32_t>(other + kPlayerAi);
        if (!(rating > load<float>(otherAi + kAiRating))) continue;
        // The state byte is read once per comparison, as in the original.
        if (load<uint8_t>(otherAi + kAiState) == kAiStateExcluded) continue;
        if (load<uint8_t>(otherAi + kAiState) < kAiStateMin) continue;
        if (!(kTargetNear > load<float>(otherAi + kAiDistance))) continue;
        if (call_game<int32_t>(kTypeRangeFlag, other) == 1) return 1;
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05BA00, ai_other_player_lower_profile, game::player::other_player_lower_profile)
VS2_GAME_FUNCTION(0x0C067F9C, ai_type_range_flag, game::player::type_range_flag)
