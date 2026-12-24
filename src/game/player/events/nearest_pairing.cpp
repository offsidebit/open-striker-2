// Pairing of the players of two teams in a scan record: every player of the first team claims the nearest player of
// the second team that is still free, and that player's point is moved to a spot one unit from the claimer, toward
// the first team's target point. Used by the set-piece set-up routines and the per-frame action dispatcher.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/functions.h"

namespace vs2::game::player {
namespace {

// Fields of the match context (r14).
constexpr uint32_t kContextAngleRoutine = 0;   // word: math_atan2_fixed(fr4, fr5) -> 16-bit angle in r0
constexpr uint32_t kContextTeams = 76;         // words: team records
constexpr uint32_t kContextPlayers = 196;      // words: player records

// Fields of the scan record.
constexpr uint32_t kScanFirstTeam = 8;         // u8: index into the context's teams
constexpr uint32_t kScanSecondTeam = 9;        // u8
constexpr uint32_t kScanMode = 10;             // u8: 4, 5 or another value selects the depth limit
constexpr uint32_t kScanDirection = 28;        // float: > 0 selects the first team's state byte at +60
constexpr uint32_t kScanDepthMargin = 52;      // float, mode 5 only
constexpr uint32_t kScanLockedSlots = 280;     // words: 1 marks a slot of the second team as always taken

// Fields of a team record.
constexpr uint32_t kTeamPlayers = 4;           // 11 words: indices into the context's players
constexpr uint32_t kTeamStateA = 60;           // s8
constexpr uint32_t kTeamStateB = 61;           // s8
constexpr uint32_t kTeamDepthScale = 72;       // float
constexpr uint32_t kTeamTargetA = 752;         // float
constexpr uint32_t kTeamTargetB = 756;         // float
constexpr uint32_t kTeamPlayerCount = 11;

// Fields of a player record and of the record it points to.
constexpr uint32_t kPlayerPoint = 3328;        // word: record holding the player's point
constexpr uint32_t kPointOldA = 456, kPointOldB = 460;   // floats: the point before the last move
constexpr uint32_t kPointA = 464, kPointB = 468;         // floats: the point (a is the depth, b the lateral offset)
constexpr uint32_t kPointLocked = 15;          // s8: 1 excludes the player

constexpr float kLateralLimit = 0x1.419998p+4f;     // game value 20.099998 (0x41A0CCCC)
constexpr float kDepthScaleDefault = 0x1.208f5cp+5f;  // game value 36.07 (0x421047AE), also the mode-5 base
constexpr float kDepthScaleMode4 = 0x1.088f5cp+5f;    // game value 33.07 (0x420447AE)
constexpr float kTinyDistanceSquared = 0x1.ad7f28p-24f;  // game value 9.9999994e-08 (0x33D6BF94)
constexpr float kNoDistance = 0x1.f4p+8f;           // 500
constexpr float kHalf = 0.5f;
constexpr float kStep = 1.0f;
constexpr int32_t kStateBlocked = 3;
constexpr int8_t kNoPlayer = -2;

uint32_t team_player_point(uint32_t team, uint32_t slot, ContextPointer context) {
    const uint32_t index = load<uint32_t>(team + kTeamPlayers + 4 * slot);
    return load<uint32_t>(load<uint32_t>(context.address + kContextPlayers + 4 * index) + kPlayerPoint);
}

}  // namespace

// player_pair_nearest_players @0C0F205E: see the file comment. The scan record names two teams. Nothing happens when the first
// team's state byte (+60 when the record's direction is positive, else +61) is 3. Every second-team slot gets a
// "taken" flag: set for locked slots, for slot 0 and for every slot in mode 4, clear otherwise. Then each claimer
// of the first team whose point is within 20.1 of the line and not beyond a mode-dependent depth limit (a limit
// that depends on the first team's state byte too) picks the nearest second-team player that is neither excluded
// nor taken; that player's point is moved one unit from the claimer toward the first team's target point, the old
// point is kept in +456/+460 and the slot becomes taken.
void player_pair_nearest_players(uint32_t scan, ContextPointer context) {
    SavedCalleeSavedFloats saved_floats;  // the original keeps fr12..fr15 saved around its constants
    PointXZ second_points[kTeamPlayerCount];
    bool taken[kTeamPlayerCount];
    const uint32_t first_team =
        load<uint32_t>(context.address + kContextTeams + 4 * load<uint8_t>(scan + kScanFirstTeam));
    const uint32_t second_team =
        load<uint32_t>(context.address + kContextTeams + 4 * load<uint8_t>(scan + kScanSecondTeam));

    // The first team's state byte: +60 while the record's direction is positive, +61 otherwise.
    const auto first_team_state = [&]() {
        return load<int8_t>(first_team + (load<float>(scan + kScanDirection) > 0.0f ? kTeamStateA : kTeamStateB));
    };
    const auto state_is_blocked = [&](bool use_a) {
        return load<int8_t>(first_team + (use_a ? kTeamStateA : kTeamStateB)) == kStateBlocked;
    };
    if (first_team_state() == kStateBlocked) return;

    const uint8_t mode = load<uint8_t>(scan + kScanMode);
    for (uint32_t slot = 0; static_cast<int32_t>(slot) < static_cast<int32_t>(kTeamPlayerCount); ++slot) {
        const uint32_t point = team_player_point(second_team, slot, context);
        second_points[slot] = {load<float>(point + kPointA), load<float>(point + kPointB)};
        // In mode 4 the original also reads a word of the record indexed by the player's kind, but every outcome
        // of the tests after it marks the slot taken, so only the result is kept.
        taken[slot] = load<uint32_t>(scan + kScanLockedSlots + 4 * slot) == 1 || slot == 0 || mode == 4;
    }

    const uint32_t list_end = first_team + kTeamPlayers + 4 * kTeamPlayerCount;
    for (uint32_t cursor = first_team + kTeamPlayers; cursor < list_end; cursor += 4) {
        const uint32_t claimer = load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(cursor));
        const uint32_t claimer_point = load<uint32_t>(claimer + kPlayerPoint);
        PointXZ own{load<float>(claimer_point + kPointA), load<float>(claimer_point + kPointB)};
        int32_t best = kNoPlayer;
        float best_distance = kNoDistance;
        if (load<int8_t>(claimer_point + kPointLocked) == 1) continue;
        float lateral = own.z;
        if (0.0f > lateral) lateral = -lateral;
        if (lateral > kLateralLimit) continue;

        // Depth limit by mode; a first-team state byte of 3 on the far side of it rejects the claimer.
        const float depth = own.x;
        const float team_depth = load<float>(first_team + kTeamDepthScale);
        bool rejected;
        if (mode == 5) {
            const float limit = team_depth * kDepthScaleDefault;
            const bool near_side = depth > limit;
            rejected = false;
            if (state_is_blocked(near_side)) {
                const float second_limit = (limit + load<float>(scan + kScanDepthMargin)) * kHalf;
                rejected = state_is_blocked(depth > second_limit);
            }
        } else if (mode == 4) {
            rejected = state_is_blocked(depth > team_depth * kDepthScaleMode4);
        } else {
            rejected = state_is_blocked(depth > team_depth * kDepthScaleDefault);
        }
        if (rejected) continue;

        for (uint32_t other = 0; static_cast<int32_t>(other) < static_cast<int32_t>(kTeamPlayerCount); ++other) {
            const float dx = own.z - second_points[other].z;
            const float dy = own.x - second_points[other].x;
            const float squared = dx * dx + dy * dy;
            const float distance = kTinyDistanceSquared > squared ? 0.0f : std::sqrt(squared);
            const uint32_t other_point = team_player_point(second_team, other, context);
            if (load<int8_t>(other_point + kPointLocked) == 1) continue;
            if (taken[other]) continue;
            if (best == kNoPlayer || best_distance > distance) {
                best = static_cast<int32_t>(other);
                best_distance = distance;
            }
        }
        if (best == kNoPlayer) continue;

        const int32_t angle = static_cast<int16_t>(
            call::math_atan2_fixed(load<float>(first_team + kTeamTargetA) - own.x,
                               load<float>(first_team + kTeamTargetB) - own.z));
        call::math_polar_offset16(static_cast<uint32_t>(angle) & 0xFFFF, own.x, own.z,
                        own.x, own.z, kStep);

        const uint32_t chosen = team_player_point(second_team, static_cast<uint32_t>(best), context);
        store<float>(chosen + kPointA, own.x);
        store<float>(chosen + kPointB, own.z);
        store<float>(chosen + kPointOldA, load<float>(chosen + kPointA));
        store<float>(chosen + kPointOldB, load<float>(chosen + kPointB));
        taken[best] = true;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F205E, player_pair_nearest_players, game::player::player_pair_nearest_players)
