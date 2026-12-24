// The "move" action of the AI step's priority list (ai/action_select.cpp): the heading used after a reset (step
// +24) becomes the slot's heading (+12) turned by an eighth of a turn (a quarter when the team's heading is at least
// 20479 off the slot's) to one side, or the slot's heading itself when no team mate is inside the cone in front of
// the player. The side follows the nearest mate's facing, its distance in z, the team's tactic and flags, and - for
// tactic 1 (or 0 with flag 2) - the bearings from the step's player toward the two mates the side record names
// besides the one the step player's team record (+4) names. Always returns 1.
#include <cmath>

#include <utility>

#include "abi.h"
#include "guest.h"
#include "match/functions.h"
#include "math/functions.h"
#include "player/functions.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepCount = 1;            // byte: added to the reach
constexpr uint32_t kStepPlayer = 4;           // word: number of the step's player
constexpr uint32_t kStepSlotHeading = 12;     // word: the slot's heading
constexpr uint32_t kStepTeamHeading = 16;     // word: the team's heading
constexpr uint32_t kStepRestHeading = 24;     // word: heading used after a reset
constexpr uint32_t kStepReachBonus = 45;      // signed byte: added to the reach

// Match context (r14).
constexpr uint32_t kContextAngle = 0;         // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextTeams = 76;        // words: team records by side
constexpr uint32_t kContextPlayers = 196;     // words: player records by number

// Player and team records.
constexpr uint32_t kPlayerSide = 14;          // signed byte
constexpr uint32_t kPlayerConeSide = 15;      // signed byte handed to the cone search
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerTeam = 0xD00;       // word: team record
constexpr uint32_t kTeamKey = 4;              // word: compared with the side record's three mate numbers
constexpr uint32_t kTeamRating = 148;         // float
constexpr uint32_t kTeamTactic = 178;         // byte
constexpr uint32_t kTeamFlags = 180;          // word: bit 1 (tactic 0) and bit 4 tested
constexpr uint32_t kSideMates = 824;          // three words: mate numbers

constexpr uint32_t kNearestKey = 4;           // word of the cone search's result: a player number

constexpr float kReachBase = 7.0f, kConeWidth = 3.0f, kCloseZ = 0.5f;
constexpr int32_t kGapSmall = 4095, kGapWide = 28671, kGapQuarter = 20479;
constexpr int32_t kEighthTurn = 8191, kQuarterTurn = 16383;

int32_t magnitude(int32_t value) { return value >= 0 ? value : -value; }

}  // namespace

// ai_pick_rest_heading
int32_t pick_rest_heading(uint32_t step, uint32_t player, ContextPointer context) {
    // Locals of the original's frame.
    const uint32_t ctx = context.address;

    const int32_t reachBonus = load<int8_t>(step + kStepReachBonus);
    const uint32_t reachSteps = load<uint8_t>(step + kStepCount) + static_cast<uint32_t>(reachBonus);
    const uint32_t teamHeading = load<uint32_t>(step + kStepTeamHeading);
    const int32_t teamGap = static_cast<int16_t>(teamHeading - load<uint32_t>(step + kStepSlotHeading));
    const uint32_t slotHeading = load<uint32_t>(step + kStepSlotHeading);
    const float reach = static_cast<float>(static_cast<int32_t>(reachSteps)) + kReachBase;
    const uint32_t coneSide = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerConeSide)));
    const uint32_t nearest = call::team_nearest_in_cone(player, coneSide, slotHeading, 0.0f, reach, kConeWidth);
    const auto player_number = [&](uint32_t number) { return load<uint32_t>(ctx + kContextPlayers + 4 * number); };
    const uint32_t mateTeam = load<uint32_t>(player_number(load<uint32_t>(step + kStepPlayer)) + kPlayerTeam);
    if (nearest == 0) {
        store<uint32_t>(step + kStepRestHeading, slotHeading & 0xFFFF);
        return 1;
    }
    const uint32_t facing = call::player_get_angle16_biased(nearest);
    const int32_t facingGap = static_cast<int16_t>(facing - load<uint32_t>(step + kStepSlotHeading));
    const auto toward = [&](bool positive) { return positive ? 1 : -1; };

    int32_t side;
    if (magnitude(teamGap) >= kGapSmall && !(magnitude(teamGap) >= kGapWide)) {
        const uint32_t nearestPlayer = player_number(load<uint32_t>(nearest + kNearestKey));
        const float dz = std::fabs(load<float>(nearestPlayer + kPlayerZ) - load<float>(player + kPlayerZ));
        if (kCloseZ > dz)
            side = toward(teamGap > 0);
        else if ((load<uint32_t>(mateTeam + kTeamFlags) & 0x10) != 0)
            side = toward(facingGap > 0);
        else
            side = toward(!(facingGap > 0));
    } else {
        const uint8_t tactic = load<uint8_t>(mateTeam + kTeamTactic);
        const bool compareMates = tactic == 1 || (tactic == 0 && (load<uint32_t>(mateTeam + kTeamFlags) & 0x2) != 0);
        if (!compareMates) {
            side = toward(!(facingGap > 0));
        } else {
            // The two mates of the side record other than the one the step's team names.
            const uint32_t mate = player_number(load<uint32_t>(step + kStepPlayer));
            const int32_t mateSide = load<int8_t>(mate + kPlayerSide);
            const uint32_t sideRecord = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(mateSide));
            const auto side_mate = [&](uint32_t index) { return load<uint32_t>(sideRecord + kSideMates + 4 * index); };
            uint32_t first, second;
            if (side_mate(0) == load<uint32_t>(mateTeam + kTeamKey)) {
                first = side_mate(1), second = side_mate(2);
            } else if (side_mate(1) == load<uint32_t>(mateTeam + kTeamKey)) {
                first = side_mate(0), second = side_mate(2);
            } else {
                first = side_mate(0), second = side_mate(1);
            }
            // Bearing from the step's player to `candidate`, relative to the slot's heading.
            const auto bearing_of = [&](uint32_t candidate) -> int16_t {
                const float dz = load<float>(candidate + kPlayerZ) - load<float>(mate + kPlayerZ);
                const float dx = load<float>(candidate + kPlayerX) - load<float>(mate + kPlayerX);
                const uint32_t angle = static_cast<uint32_t>(call::math_atan2_fixed(dx, dz));
                return static_cast<int16_t>(angle - load<uint32_t>(step + kStepSlotHeading));
            };
            uint32_t leading = player_number(first), other = player_number(second);
            // The candidate with the lower rating leads.
            if (!(load<float>(load<uint32_t>(other + kPlayerTeam) + kTeamRating) >
                  load<float>(load<uint32_t>(leading + kPlayerTeam) + kTeamRating))) {
                std::swap(leading, other);
            }
            const int16_t firstGap = bearing_of(leading), secondGap = bearing_of(other);
            bool againstFacing;
            if (facingGap > 0) {
                againstFacing = !(firstGap >= 0) || !(secondGap >= 0);
            } else if (!(facingGap >= 0)) {
                againstFacing = firstGap > 0 || secondGap > 0;
            } else {
                againstFacing = false;
            }
            if (againstFacing)
                side = toward(!(facingGap > 0));
            else
                side = toward(firstGap > 0);
        }
    }

    const int32_t turn = side * (magnitude(teamGap) >= kGapQuarter ? kQuarterTurn : kEighthTurn);
    store<uint32_t>(step + kStepRestHeading,
                    (static_cast<uint32_t>(turn) + load<uint32_t>(step + kStepSlotHeading)) & 0xFFFF);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07D618, ai_pick_rest_heading, game::player::pick_rest_heading)
