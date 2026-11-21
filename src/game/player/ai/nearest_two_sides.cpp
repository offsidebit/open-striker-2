// Finds the two nearest team-mates (candidates 1..10 of the context's player list) on either side of a record's
// player along the attack direction and stores the heading to each: +112 for the one whose ratio dx / dz is positive,
// +108 for the other. A candidate counts when it stands nearer the centre line than the player (by |x|),
// is farther than `reach` (a reach of zero accepts any), and lies ahead (dx >= 0, with the direction flipped by the
// player's team record byte +48). Each side keeps the candidate with the smallest |ratio| (initially 1000); a point
// that is almost level with the player (|dz / dx| below 0.25) is pulled towards the touchline z = +-34 (halfway there).
// The context (r14) is the match context: +76 team records, +196 players, and its first word is the heading function
// (atan2 of dx, dz).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kFirstCandidate = 1, kEndCandidate = 11;

constexpr uint32_t kRecordPlayer = 0;
constexpr uint32_t kRecordHeadingNegative = 108;     // word: heading to the negative-ratio point
constexpr uint32_t kRecordHeadingPositive = 112;     // word: heading to the positive-ratio point
constexpr uint32_t kPlayerSide = 14;                 // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144; // floats
constexpr uint32_t kTeamDirection = 48;              // s8

constexpr float kFar = 1000.0f;
constexpr float kLevelRatio = 0.25f;
constexpr float kTouchline = 34.0f;
constexpr float kZeroReplacement = 0x1.47ae14p-7f;   // 0.01: stands in for dz = 0
constexpr float kHalf = 2.0f;

constexpr uint32_t kFrameBytes = 44 + 16;            // saved registers plus the two points
constexpr uint32_t kNegativeX = 0, kNegativeZ = 4;
constexpr uint32_t kPositiveX = 8, kPositiveZ = 12;

// Pulls a point that is almost level with the player halfway to the touchline on its side.
void pull_towards_touchline(float playerX, float playerZ, uint32_t pointX, uint32_t pointZ) {
    const float ratio = std::fabs(playerZ - load<float>(pointZ)) / std::fabs(playerX - load<float>(pointX));
    if (!(kLevelRatio > ratio)) return;
    const float z = load<float>(pointZ);
    const float shifted = z > 0.0f ? z + kTouchline : z + -kTouchline;
    store<float>(pointZ, shifted / kHalf);
}

// A signed byte used as a table index, sign-extended the way the original does before scaling it.
uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

void player_scan_nearest_two_sides(uint32_t record, float reach, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const float reachSquared = reach * reach;
    float negativeBest = -kFar;
    float positiveBest = kFar;
    for (uint32_t slot : {frame[kPositiveX], frame[kPositiveZ], frame[kNegativeX], frame[kNegativeZ]}) {
        store<float>(slot, 0.0f);
    }
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);

    for (uint32_t index = kFirstCandidate; index < kEndCandidate; ++index) {
        const uint32_t other = load<uint32_t>(context.address + kContextPlayers + 4 * index);
        if (std::fabs(load<float>(other + kPlayerX)) > std::fabs(load<float>(player + kPlayerX))) continue;

        if (!(reachSquared == 0.0f)) {
            g_cpu.fr.f[4] = load<float>(player + kPlayerX) - load<float>(other + kPlayerX);
            g_cpu.fr.f[5] = load<float>(player + kPlayerZ) - load<float>(other + kPlayerZ);
            g_cpu.fr.f[6] = 0.0f;
            g_cpu.fr.f[7] = 0.0f;
            op_fipr(&g_cpu, 1, 1);
            if (reachSquared > g_cpu.fr.f[7]) continue;
        }

        const uint32_t team = load<uint32_t>(
            context.address + kContextTeams + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
        float dx;
        float dz;
        if (load<int8_t>(team + kTeamDirection) == 0) {
            dx = load<float>(other + kPlayerX) - load<float>(player + kPlayerX);
            dz = load<float>(other + kPlayerZ) - load<float>(player + kPlayerZ);
        } else {
            dx = load<float>(player + kPlayerX) - load<float>(other + kPlayerX);
            dz = load<float>(player + kPlayerZ) - load<float>(other + kPlayerZ);
        }
        if (0.0f > dx) continue;
        if (dz == 0.0f) dz = kZeroReplacement;
        const float ratio = dx / dz;
        if (ratio > 0.0f) {
            if (!(positiveBest > ratio)) continue;
            positiveBest = ratio;
            store<float>(frame[kPositiveX], load<float>(other + kPlayerX));
            store<float>(frame[kPositiveZ], load<float>(other + kPlayerZ));
        } else {
            if (!(ratio > negativeBest)) continue;
            negativeBest = ratio;
            store<float>(frame[kNegativeX], load<float>(other + kPlayerX));
            store<float>(frame[kNegativeZ], load<float>(other + kPlayerZ));
        }
    }

    const float playerX = load<float>(player + kPlayerX);
    const float playerZ = load<float>(player + kPlayerZ);
    pull_towards_touchline(playerX, playerZ, frame[kPositiveX], frame[kPositiveZ]);
    pull_towards_touchline(playerX, playerZ, frame[kNegativeX], frame[kNegativeZ]);

    const uint32_t headingFunction = load<uint32_t>(context.address);
    const uint32_t positive = static_cast<uint16_t>(call_game<int32_t>(
        headingFunction, load<float>(frame[kPositiveX]) - playerX, load<float>(frame[kPositiveZ]) - playerZ));
    store<uint32_t>(record + kRecordHeadingPositive, positive);
    {
        PushedWords pushed{record + kRecordHeadingNegative};
        const uint32_t negative = static_cast<uint16_t>(call_game<int32_t>(
            load<uint32_t>(context.address), load<float>(frame[kNegativeX]) - playerX,
            load<float>(frame[kNegativeZ]) - playerZ));
        store<uint32_t>(record + kRecordHeadingNegative, negative);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A43E6, player_scan_nearest_two_sides, game::player::player_scan_nearest_two_sides)
