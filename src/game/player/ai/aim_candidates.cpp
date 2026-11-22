// The two player choices of a team action record (also used for set pieces): the team's player nearest to the
// point just ahead of its first named player, and the player of the record's other side nearest to that choice.
// Both searches measure on the players' AI positions and keep the nearest one within 500 units.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Action record.
constexpr uint32_t kRecordTeam = 0x08;        // u8: the team whose player is chosen first
constexpr uint32_t kRecordOtherTeam = 0x09;   // u8: the team searched for the second choice
constexpr uint32_t kRecordFirst = 0x0D;       // s8: the first choice (player number), kNoPlayer when unset
constexpr uint32_t kRecordExcludedA = 0x50, kRecordExcludedB = 0x51;   // u8: players the first choice skips

// Team record.
constexpr uint32_t kTeamFirstPlayer = 0x08, kTeamLastPlayer = 0x2C;   // words: its range of player numbers
constexpr uint32_t kTeamFirstNamed = 0x318, kTeamSecondNamed = 0x31C; // words: player numbers

// Player record and the AI record its word +0xD00 points to.
constexpr uint32_t kPlayerAngle = 0x2C;    // word, handed to math_polar_offset16 as the angle
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiX = 0x1D0, kAiZ = 0x1D4;
constexpr uint32_t kAiExcluded = 0x0F;     // s8: 1 keeps the player out of both searches

constexpr int32_t kNoPlayer = -2;
constexpr float kSearchRadius = 500.0f;
constexpr float kAheadDistance = 21.0f;
constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // the game's 1e-7 (0x33D6BF94): below it the distance is 0

uint32_t ai_record(const MatchContext& match, int32_t number) {
    return load<uint32_t>(match.player(number) + kPlayerAi);
}

// The planar distance of (dx, dz) the way both searches compute it: no square root of a (near) zero square.
float planar_distance(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// The player of the record's team (+0x08) nearest to the point 21 units ahead of the team's first named player
// (along that player's angle), skipping players flagged in their AI record, the named player himself and the two
// players at +0x50/+0x51. Returns kNoPlayer (-2) when nobody is within 500 units.
int32_t pick_first_candidate(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;   // r10..r13, fr15, pr and the two floats of the ahead point
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;   // math_polar_offset16(angle, &x, &z, base x, base z, radius)

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = match.team(load<uint8_t>(record + kRecordTeam));
    const uint32_t named = match.player(static_cast<int32_t>(load<uint32_t>(team + kTeamFirstNamed)));
    const uint32_t aheadX = frame[0], aheadZ = frame[4];
    call_game<void>(kPolarOffset, load<uint32_t>(named + kPlayerAngle), aheadX, aheadZ, load<float>(named + kPlayerX),
                    load<float>(named + kPlayerZ), kAheadDistance);

    int32_t best = kNoPlayer;
    float bestDistance = kSearchRadius;
    for (int32_t number = static_cast<int32_t>(load<uint32_t>(team + kTeamFirstPlayer));
         number <= static_cast<int32_t>(load<uint32_t>(team + kTeamLastPlayer)); ++number) {
        const uint32_t ai = ai_record(match, number);
        const float distance =
            planar_distance(load<float>(aheadX) - load<float>(ai + kAiX), load<float>(aheadZ) - load<float>(ai + kAiZ));
        if (load<int8_t>(ai + kAiExcluded) == 1) continue;
        if (static_cast<uint32_t>(number) == load<uint32_t>(team + kTeamFirstNamed)) continue;
        if (static_cast<uint32_t>(number) == load<uint8_t>(record + kRecordExcludedA)) continue;
        if (static_cast<uint32_t>(number) == load<uint8_t>(record + kRecordExcludedB)) continue;
        if (bestDistance > distance) {
            best = number;
            bestDistance = distance;
        }
    }
    return best;
}

// The player of the record's other team (+0x09) nearest to the first choice (+0x0D), skipping players flagged in
// their AI record and that team's second named player. Returns kNoPlayer (-2) when there is no first choice or
// nobody is within 500 units.
int32_t action_find_target(uint32_t record, ContextPointer context) {
    if (load<int8_t>(record + kRecordFirst) == kNoPlayer) return kNoPlayer;
    const MatchContext match(context);
    const uint32_t team = match.team(load<uint8_t>(record + kRecordOtherTeam));
    const uint32_t chosen = ai_record(match, load<int8_t>(record + kRecordFirst));
    const float chosenX = load<float>(chosen + kAiX);
    const float chosenZ = load<float>(chosen + kAiZ);

    int32_t best = kNoPlayer;
    float bestDistance = kSearchRadius;
    for (int32_t number = static_cast<int32_t>(load<uint32_t>(team + kTeamFirstPlayer));
         number <= static_cast<int32_t>(load<uint32_t>(team + kTeamLastPlayer)); ++number) {
        const uint32_t ai = ai_record(match, number);
        const float distance = planar_distance(chosenX - load<float>(ai + kAiX), chosenZ - load<float>(ai + kAiZ));
        if (load<int8_t>(ai + kAiExcluded) == 1) continue;
        if (static_cast<uint32_t>(number) == load<uint32_t>(team + kTeamSecondNamed)) continue;
        if (bestDistance > distance) {
            best = number;
            bestDistance = distance;
        }
    }
    return best;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1194, player_pick_first_candidate, game::player::pick_first_candidate)
VS2_GAME_FUNCTION(0x0C0F1260, player_action_find_target, game::player::action_find_target)
