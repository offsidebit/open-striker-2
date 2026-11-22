// The "move" action of the AI step's priority list (ai/action_select.cpp): the heading used after a reset (step
// +24) becomes the slot's heading (+12) turned by an eighth of a turn (a quarter when the team's heading is at least
// 20479 off the slot's) to one side, or the slot's heading itself when no team mate is inside the cone in front of
// the player. The side follows the nearest mate's facing, its distance in z, the team's tactic and flags, and - for
// tactic 1 (or 0 with flag 2) - the bearings from the step's player toward the two mates the side record names
// besides the one the step player's team record (+4) names. Always returns 1.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kNearestInCone = 0x0C0E4D5C;  // team_nearest_in_cone(player, side, heading, x0, reach, width)
constexpr uint32_t kFacingBack = 0x0C0E4EEC;     // player_get_angle16_biased(record): its heading +0x8000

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
    constexpr uint32_t kNearest = 0;     // word: the cone search's result, later the index of the second candidate
    constexpr uint32_t kMate = 4;        // word: the candidate whose bearing is computed
    constexpr uint32_t kSecondGap = 8;   // word: address of the second candidate's bearing
    constexpr uint32_t kFirstGap = 12;   // word: address of the first candidate's bearing
    constexpr uint32_t kGaps = 16;       // two s16: bearings of the candidates relative to the slot's heading
    constexpr uint32_t kCandidates = 20; // two words: mate numbers
    const uint32_t ctx = context.address;
    GuestFrame frame(56);  // six saved registers, return address and 28 bytes of locals

    const int32_t reachBonus = load<int8_t>(step + kStepReachBonus);
    const uint32_t reachSteps = load<uint8_t>(step + kStepCount) + static_cast<uint32_t>(reachBonus);
    const uint32_t teamHeading = load<uint32_t>(step + kStepTeamHeading);
    const int32_t teamGap = static_cast<int16_t>(teamHeading - load<uint32_t>(step + kStepSlotHeading));
    const uint32_t slotHeading = load<uint32_t>(step + kStepSlotHeading);
    const float reach = static_cast<float>(static_cast<int32_t>(reachSteps)) + kReachBase;
    const uint32_t coneSide = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerConeSide)));
    store<uint32_t>(frame[kNearest],
                    call_game<uint32_t>(kNearestInCone, player, coneSide, slotHeading, 0.0f, reach, kConeWidth));
    const auto player_number = [&](uint32_t number) { return load<uint32_t>(ctx + kContextPlayers + 4 * number); };
    const uint32_t mateTeam = load<uint32_t>(player_number(load<uint32_t>(step + kStepPlayer)) + kPlayerTeam);
    if (load<uint32_t>(frame[kNearest]) == 0) {
        store<uint32_t>(step + kStepRestHeading, slotHeading & 0xFFFF);
        return 1;
    }
    const uint32_t facing = call_game<uint32_t>(kFacingBack, load<uint32_t>(frame[kNearest]));
    const int32_t facingGap = static_cast<int16_t>(facing - load<uint32_t>(step + kStepSlotHeading));
    const auto toward = [&](bool positive) { return positive ? 1 : -1; };

    int32_t side;
    if (magnitude(teamGap) >= kGapSmall && !(magnitude(teamGap) >= kGapWide)) {
        const uint32_t nearestPlayer = player_number(load<uint32_t>(load<uint32_t>(frame[kNearest]) + kNearestKey));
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
            store<uint32_t>(frame[kCandidates], first);
            store<uint32_t>(frame[kCandidates + 4], second);
            const uint32_t firstTeam = load<uint32_t>(player_number(load<uint32_t>(frame[kCandidates])) + kPlayerTeam);
            const uint32_t secondTeam =
                load<uint32_t>(player_number(load<uint32_t>(frame[kCandidates + 4])) + kPlayerTeam);
            // The candidate with the higher rating is handled first.
            uint32_t leading;
            if (load<float>(secondTeam + kTeamRating) > load<float>(firstTeam + kTeamRating)) {
                store<uint32_t>(frame[kNearest], 1);
                leading = 0;
            } else {
                store<uint32_t>(frame[kNearest], 0);
                leading = 1;
            }
            // Bearing from the step's player to candidate `index`, relative to the slot's heading, into its s16.
            const auto bearing_of = [&](uint32_t index, uint32_t pointerSlot) {
                const uint32_t candidate = player_number(load<uint32_t>(frame[kCandidates + 4 * index]));
                store<uint32_t>(frame[kMate], candidate);
                const uint32_t gapAddress = frame[kGaps + 2 * index];
                store<uint32_t>(frame[pointerSlot], gapAddress);
                const PushedWords pushed{gapAddress};
                const float dz = load<float>(load<uint32_t>(frame[kMate]) + kPlayerZ) - load<float>(mate + kPlayerZ);
                const float dx = load<float>(load<uint32_t>(frame[kMate]) + kPlayerX) - load<float>(mate + kPlayerX);
                const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
                const int16_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
                const uint32_t slot = load<uint32_t>(step + kStepSlotHeading);
                store<uint16_t>(gapAddress, static_cast<uint16_t>(static_cast<uint16_t>(angle) - slot));
            };
            bearing_of(leading, kFirstGap);
            bearing_of(load<uint32_t>(frame[kNearest]), kSecondGap);
            const auto gap_at = [&](uint32_t pointerSlot) { return load<int16_t>(load<uint32_t>(frame[pointerSlot])); };
            bool againstFacing;
            if (facingGap > 0) {
                againstFacing = !(gap_at(kFirstGap) >= 0) || !(gap_at(kSecondGap) >= 0);
            } else if (!(facingGap >= 0)) {
                againstFacing = gap_at(kFirstGap) > 0 || gap_at(kSecondGap) > 0;
            } else {
                againstFacing = false;
            }
            if (againstFacing)
                side = toward(!(facingGap > 0));
            else
                side = toward(load<int16_t>(frame[kGaps + 2 * leading]) > 0);
        }
    }

    const int32_t turn = side * (magnitude(teamGap) >= kGapQuarter ? kQuarterTurn : kEighthTurn);
    store<uint32_t>(step + kStepRestHeading,
                    (static_cast<uint32_t>(turn) + load<uint32_t>(step + kStepSlotHeading)) & 0xFFFF);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07D618, ai_pick_rest_heading, game::player::pick_rest_heading)
