// Choosing who takes a set piece. The side record's point (+36, +40) falls in one of twelve zones of the pitch,
// measured with the team's x scales (+72, +76) and z scales (+64, +68) and its side bytes; the zone picks a player
// slot from a per-formation table, with up to three other slots to try when that player is unavailable, and
// otherwise the nearest available player is taken. The choice becomes the team's first named player (+792); the
// player nearest to the point after him is stored in the side record's byte +340.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Team record.
constexpr uint32_t kTeamPlayers = 4;            // words: the player numbers of the team's 11 slots
constexpr uint32_t kTeamFirstPlayer = 8, kTeamLastPlayer = 44;   // words: its range of player numbers
constexpr uint32_t kTeamSidePositive = 58, kTeamSideNegative = 59;   // s8, chosen by comparing z with a limit
constexpr uint32_t kTeamModeAhead = 60, kTeamModeBehind = 61;        // s8, chosen by comparing x with a limit
constexpr uint32_t kTeamWidthA = 64, kTeamWidthB = 68;               // floats: z scales
constexpr uint32_t kTeamLengthA = 72, kTeamLengthB = 76;             // floats: x scales
constexpr uint32_t kTeamFirstNamed = 792;       // word: player number

constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiUnavailable = 15;         // s8: 1 when the player cannot be chosen
constexpr uint32_t kAiX = 464, kAiZ = 468;      // floats: the AI position

// The zone table: a row of slot bytes per formation (12 bytes), indexed by zone.
constexpr uint32_t kZoneSlots = 0x0C16E1F4, kZoneRowBytes = 12;
// Context +12 record: s8 +35 a team index; 36-byte team entries from +36 whose s8 +8 is the formation row.
constexpr uint32_t kContextSetup = 12, kSetupTeam = 35, kSetupEntries = 36, kSetupEntryBytes = 36;
constexpr uint32_t kSetupFormation = 8;

constexpr float kFar = 0x1.419998p+4f;          // 20.1 as the game stores it (0x41A0CCCC)
constexpr float kNear = 0x1.233332p+3f;         // 9.1 (0x41119999)
constexpr float kDeepA = 0x1.4ffffep+4f;        // 21 (0x41A7FFFF)
constexpr float kDeepB = 0x1.17fffep+4f;        // 17.5 (0x418BFFFF)
constexpr float kMidA = 0x1.4ffffep+3f;         // 10.5 (0x4127FFFF)
constexpr float kGoalArea = 0x1.208f5cp+5f;     // 36.07 (0x421047AE)
constexpr float kSearchRadius = 500.0f;
constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // the game's 1e-7 (0x33D6BF94)
constexpr int32_t kNoPlayer = -2;

}  // namespace

// team_choose_set_piece_taker(side): see above. When the setup record's team (+35) is another team and the point is near the
// middle line (|z| < 9.1) and, by the team's mode byte, deep in its half (beyond 36.07 times +76), or when the setup
// team is this team, the taker is simply the team's first slot.
void choose_set_piece_taker(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // r8..r13, pr and 16 bytes of locals
    constexpr uint32_t kNearestExcept = 0x0C0E1B1A;  // team_find_nearest_excl1(team, skipped, flag, x, z)
    constexpr uint32_t kSideTeam = 8;  // u8
    constexpr uint32_t kSidePointX = 36, kSidePointZ = 40;
    constexpr uint32_t kSideSecond = 340;  // s8: player number

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t teamIndex = load<uint8_t>(side + kSideTeam);
    const float x = load<float>(side + kSidePointX);
    const float z = load<float>(side + kSidePointZ);
    const uint32_t team = match.team(static_cast<int32_t>(teamIndex));

    const auto mode = [&](float limit) { return load<int8_t>(team + (x > limit ? kTeamModeAhead : kTeamModeBehind)); };
    const auto side_byte = [&](uint32_t scale, float factor) {
        const bool beyond = z > load<float>(team + scale) * factor;
        return load<int8_t>(team + (beyond ? kTeamSidePositive : kTeamSideNegative));
    };

    uint32_t zone;
    if (mode(load<float>(team + kTeamLengthA) * kDeepA) == 2) {
        if (side_byte(kTeamWidthA, kFar) == 0)
            zone = 0;
        else if (side_byte(kTeamWidthB, kFar) == 1)
            zone = 4;
        else if (side_byte(kTeamWidthA, kNear) == 0)
            zone = 1;
        else if (side_byte(kTeamWidthB, kNear) == 1)
            zone = 3;
        else
            zone = 2;
    } else if (mode(load<float>(team + kTeamLengthB) * kDeepB) == 2) {
        if (side_byte(kTeamWidthA, kFar) == 0)
            zone = 8;
        else if (side_byte(kTeamWidthB, kFar) == 1)
            zone = 5;
        else if (mode(load<float>(team + kTeamLengthA) * kMidA) == 2)
            zone = 6;
        else
            zone = 7;
    } else {
        if (side_byte(kTeamWidthA, kFar) == 0)
            zone = 9;
        else if (side_byte(kTeamWidthB, kFar) == 1)
            zone = 11;
        else
            zone = 10;
    }

    const uint32_t setup = load<uint32_t>(context.address + kContextSetup);
    bool firstSlot = load<int8_t>(setup + kSetupTeam) == static_cast<int32_t>(load<int8_t>(side + kSideTeam));
    if (!firstSlot) {
        const float absZ = 0.0f > z ? -z : z;
        firstSlot = kNear > absZ && mode(load<float>(team + kTeamLengthB) * kGoalArea) == 3;
    }

    if (firstSlot) {
        store<uint32_t>(team + kTeamFirstNamed, load<uint32_t>(team + kTeamPlayers));
    } else {
        const uint32_t entryOffset = kSetupEntryBytes * teamIndex;
        // The slot player chosen by the zone table, re-reading the formation row each time as the original does.
        const auto slot_player = [&](uint32_t column) {
            const uint32_t entry = load<uint32_t>(context.address + kContextSetup) + kSetupEntries + entryOffset;
            const int32_t formation = load<int8_t>(entry + kSetupFormation);
            const uint32_t slot = load<uint8_t>(kZoneSlots + kZoneRowBytes * formation + column);
            return load<uint32_t>(team + kTeamPlayers + 4 * slot);
        };
        const auto ai_flag = [&](uint32_t number) {
            return load<int8_t>(load<uint32_t>(match.player(static_cast<int32_t>(number)) + kPlayerAi) +
                                kAiUnavailable);
        };

        uint32_t taker = slot_player(zone);
        if (ai_flag(taker) == 1) {
            // Further zone columns to try, for the zones that have them.
            uint32_t fallback[3];
            bool hasFallback = true;
            switch (zone) {
                case 0: fallback[0] = 8, fallback[1] = 9, fallback[2] = 1; break;
                case 4: fallback[0] = 5, fallback[1] = 11, fallback[2] = 3; break;
                case 1: fallback[0] = 2, fallback[1] = 3, fallback[2] = 8; break;
                case 3: fallback[0] = 2, fallback[1] = 1, fallback[2] = 5; break;
                case 2: fallback[0] = 3, fallback[1] = 1, fallback[2] = 6; break;
                default: hasFallback = false; break;
            }
            bool found = false;
            if (hasFallback) {
                for (const uint32_t column : fallback) {
                    taker = slot_player(column);
                    if (ai_flag(taker) == 0) {
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                int32_t best = kNoPlayer;
                float bestDistance = kSearchRadius;
                for (int32_t number = static_cast<int32_t>(load<uint32_t>(team + kTeamFirstPlayer));
                     number <= static_cast<int32_t>(load<uint32_t>(team + kTeamLastPlayer)); ++number) {
                    const uint32_t ai = load<uint32_t>(match.player(number) + kPlayerAi);
                    const float dx = x - load<float>(ai + kAiX);
                    const float dz = z - load<float>(ai + kAiZ);
                    const float squared = dx * dx + dz * dz;
                    const float distance = kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
                    if (load<int8_t>(ai + kAiUnavailable) == 1) continue;
                    if (bestDistance > distance) {
                        bestDistance = distance;
                        best = number;
                    }
                }
                taker = static_cast<uint32_t>(best);
            }
        }
        store<uint32_t>(team + kTeamFirstNamed, taker);
    }
    const int32_t second =
        call_game<int32_t>(kNearestExcept, teamIndex, load<uint32_t>(team + kTeamFirstNamed), 1u, x, z);
    store<int8_t>(side + kSideSecond, static_cast<int8_t>(second));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1790, team_choose_set_piece_taker, game::player::choose_set_piece_taker)
