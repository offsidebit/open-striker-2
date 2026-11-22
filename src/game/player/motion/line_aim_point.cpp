// The aim point of an AI record walking with its team's line: x is the line the team holds (or the reach of its
// level when the team's mode byte says so), z the player's axis step plus the depth of the team's current lane.
// When the active player and the record's player are on the same lane side, the point is limited like any target
// point and, if the path to it passes right by both players far out on the pitch, z is taken from the crossing.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // the game's 1e-7 (0x33D6BF94): below it the distance is 0

float planar_distance(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// player_compute_aim_point(record, &x, &z): `record` is an AI record (+0 the body record, +12 its team, +13 the
// other team, +280 eleven floats indexed by the team's level).
void compute_aim_point(uint32_t record, uint32_t xOut, uint32_t zOut, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 60;   // r9..r13, fr15, pr and 32 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalCrossZ = 4, kLocalZ = 8, kLocalCrossX = 12;
    constexpr uint32_t kStepAxis = 0x0C0C9896;            // player_step_axis(record, level) -> float
    constexpr uint32_t kLimitTargetPoint = 0x0C0C8F74;    // player_limit_target_point(record, &x, &z, kind)
    constexpr uint32_t kSegmentIntersection = 0x0C109D98; // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0

    constexpr uint32_t kRecordBody = 0, kRecordTeam = 12, kRecordOtherTeam = 13;
    constexpr uint32_t kRecordLevelReach = 280;           // floats, indexed by level + 1 (0..10)
    constexpr uint32_t kTeamReachScale = 52;              // float
    constexpr uint32_t kTeamSidePositive = 58, kTeamSideNegative = 59;   // s8, chosen by the sign of a z
    constexpr uint32_t kTeamModeAhead = 60, kTeamModeBehind = 61;        // s8, chosen by comparing two x
    constexpr uint32_t kTeamLaneDepths = 64;              // floats indexed by the lane
    constexpr uint32_t kTeamLane = 640;                   // word
    constexpr uint32_t kTeamLevel = 688;                  // s8
    constexpr uint32_t kTeamLineMode2 = 708, kTeamLineMode3 = 712;   // floats
    constexpr uint32_t kTeamActive = 776;                 // word: player number
    constexpr uint32_t kOtherTeamLine = 880;              // float
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiLineMode = 176;                 // s8
    constexpr uint32_t kAiLineX = 524, kAiLineZ = 528;    // floats: the far end of the active player's line

    constexpr float kLaneDepthScale = 4.0f;
    constexpr int32_t kMaxLevel = 10;
    constexpr int8_t kModeReach = 2, kModeLimit = 3;
    constexpr int32_t kLimitKind = 1;
    constexpr float kNear = 0x1.999998p-1f;               // 0.8 as the game stores it (0x3F4CCCCC)
    constexpr float kFarOut = 0x1.b0ccccp+4f;             // 27.05 (0x41D86666)

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t body = load<uint32_t>(record + kRecordBody);
    const uint32_t team = match.team(load<int8_t>(record + kRecordTeam));
    const uint32_t otherTeam = match.team(load<int8_t>(record + kRecordOtherTeam));
    const uint32_t active = match.player(static_cast<int32_t>(load<uint32_t>(team + kTeamActive)));
    const uint32_t activeAi = load<uint32_t>(active + kPlayerAi);
    const int32_t lineMode = load<int8_t>(activeAi + kAiLineMode);
    const float laneDepth =
        load<float>(team + kTeamLaneDepths + 4 * load<uint32_t>(team + kTeamLane)) * kLaneDepthScale;
    store<float>(frame[kLocalZ],
                 call_game<float>(kStepAxis, record, static_cast<int32_t>(load<int8_t>(team + kTeamLevel))) +
                     laneDepth);

    float line;
    if (lineMode == 3) {
        line = load<float>(team + kTeamLineMode3);
    } else if (lineMode == 2) {
        line = load<float>(team + kTeamLineMode2);
    } else {
        line = load<float>(otherTeam + kOtherTeamLine);
    }
    store<float>(frame[kLocalX], line);

    int32_t level = load<int8_t>(team + kTeamLevel) + 1;
    if (level < 0) {
        level = 0;
    } else if (level > kMaxLevel) {
        level = kMaxLevel;
    }
    const float reach = load<float>(team + kTeamReachScale) * load<float>(record + kRecordLevelReach + 4 * level);
    const bool reachAhead = reach > load<float>(frame[kLocalX]);
    const int8_t reachMode = load<int8_t>(team + (reachAhead ? kTeamModeAhead : kTeamModeBehind));
    if (reachMode == kModeReach) store<float>(frame[kLocalX], reach);

    const bool activePositive = load<float>(active + kPlayerZ) > 0.0f;
    const int32_t side = load<int8_t>(team + (activePositive ? kTeamSidePositive : kTeamSideNegative));
    if (static_cast<uint32_t>(side) == load<uint32_t>(team + kTeamLane)) {
        const bool bodyAhead = load<float>(body + kPlayerX) > load<float>(active + kPlayerX);
        if (load<int8_t>(team + (bodyAhead ? kTeamModeAhead : kTeamModeBehind)) == kModeLimit) {
            call_game(kLimitTargetPoint, record, frame[kLocalX], frame[kLocalZ], kLimitKind);
            const int32_t crossed = call_game<int32_t>(
                kSegmentIntersection, frame[kLocalCrossX], frame[kLocalCrossZ], load<float>(body + kPlayerX),
                load<float>(body + kPlayerZ), load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]),
                load<float>(active + kPlayerX), load<float>(active + kPlayerZ), load<float>(activeAi + kAiLineX),
                load<float>(activeAi + kAiLineZ));
            if (crossed == 1) {
                const float crossX = load<float>(frame[kLocalCrossX]);
                const float crossZ = load<float>(frame[kLocalCrossZ]);
                const float fromBody =
                    planar_distance(load<float>(body + kPlayerX) - crossX, load<float>(body + kPlayerZ) - crossZ);
                const float fromActive = planar_distance(load<float>(active + kPlayerX) - crossX,
                                                         load<float>(active + kPlayerZ) - crossZ);
                if (kNear > fromBody && kNear > fromActive && std::fabs(load<float>(frame[kLocalCrossZ])) > kFarOut) {
                    store<float>(frame[kLocalZ], load<float>(frame[kLocalCrossZ]) - laneDepth);
                }
            }
        }
    }
    store<float>(xOut, load<float>(frame[kLocalX]));
    store<float>(zOut, load<float>(frame[kLocalZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0CA0EA, player_compute_aim_point, game::player::compute_aim_point)
