// Whether the runs of two players cross: each player's AI target point (from the target pick) and heading give a
// short segment, and the pair "meets" when the segments intersect at nearly the same distance from both.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/functions.h"
#include "player/ai/functions.h"
#include "player/events/functions.h"
#include "player/fields.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

// Fields of a player.
constexpr uint32_t kPlayerNumber = 12;   // s8
constexpr uint32_t kPlayerHeading = 40;  // word: 16-bit heading
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;  // pointer: the AI state record

// Fields of the AI state record.
constexpr uint32_t kStateUrgency = 148;  // float
// Written by the target pick:
constexpr uint32_t kStateTargetX = 576, kStateTargetZ = 580;
constexpr uint32_t kStateTargetWeight = 584;  // word
constexpr uint32_t kStateTargetReach = 592;   // float
constexpr uint32_t kStateTargetHeading = 596;  // word: 16-bit heading
constexpr uint32_t kStateTargetKind = 588;     // s8

constexpr uint32_t kQuarterTurn = 16383, kHalfTurn = 32768, kThreeQuarterTurn = 49153;
constexpr int32_t kQuarter = 16383, kHalf = 32767;
constexpr float kNearWidth = 0x1.47ae10p-3f;       // 0.16 (0x3E23D708)
constexpr float kFarWidth = 0x1.999998p-2f;        // 0.4 (0x3ECCCCCC)
constexpr float kReachMargin = -0x1.999998p-4f;    // -0.1 (0xBDCCCCCC)
constexpr float kRunLength = 0x1.999998p-1f;       // 0.8 (0x3F4CCCCC)
constexpr float kBackLength = 0x1.999998p-5f;      // 0.05 (0x3D4CCCCC)
constexpr float kMinSquaredDistance = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94)

// Distance between two points, 0 when they (nearly) coincide.
float distance(float x, float z, float toX, float toZ) {
    const float dx = x - toX;
    const float dz = z - toZ;
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    if (kMinSquaredDistance > squared) return 0.0f;
    return std::sqrt(squared);
}

// One of the two players: his record, his AI state and the target his AI picked.
struct Runner {
    uint32_t player = 0, state = 0;
    float targetX = 0.0f, targetZ = 0.0f, reach = 0.0f;
    int32_t weight = 0;
    uint32_t heading = 0;
    uint8_t kind = 0;
};

Runner pick_target(uint32_t player) {
    Runner runner;
    runner.player = player;
    runner.state = load<uint32_t>(player + kPlayerState);
    call::player_ai_pick_target_point(player);
    runner.targetX = load<float>(runner.state + kStateTargetX);
    runner.targetZ = load<float>(runner.state + kStateTargetZ);
    runner.weight = load<int32_t>(runner.state + kStateTargetWeight);
    runner.reach = load<float>(runner.state + kStateTargetReach);
    runner.heading = load<uint32_t>(runner.state + kStateTargetHeading);
    runner.kind = load<uint8_t>(runner.state + kStateTargetKind);
    return runner;
}

// `weight` over `other`: 1 for equal ones, 0 when either is 0.
float weight_ratio(int32_t weight, int32_t other) {
    if (weight == other) return 1.0f;
    if (weight == 0 || other == 0) return 0.0f;
    return static_cast<float>(weight) / static_cast<float>(other);
}

// The point `length` from (x, z) along `heading`.
PointXZ along(uint32_t heading, float x, float z, float length) {
    PointXZ point;
    call::math_polar_offset16(heading, point.x, point.z, x, z, length);
    return point;
}

float distance(const PointXZ& a, const PointXZ& b) { return distance(a.x, a.z, b.x, b.z); }

}  // namespace

// player_pair_check_lerp_and_intersection(player, other) -> 1 when the runs cross. The player with the lower target weight (the first on
// a tie) runs crosswise: a segment across its target point, half as wide as the gap between the two headings allows
// (0.16 to 0.4), turned a quarter of that gap towards the other's heading. The other runs 0.8 along its heading from
// the point its weighted reach puts ahead of it. They cross when the segments meet and the meeting point is within
// 0.8 of the same distance from both near ends.
int32_t pair_check_b(uint32_t player, uint32_t other) {
    if (other == player) return 0;
    if (call::player_role_check_0x11(other) == 1) return 0;
    const Runner first = pick_target(player), second = pick_target(other);

    const bool firstHeavier = first.weight > second.weight;
    const Runner& crosswise = firstHeavier ? second : first;
    const Runner& ahead = firstHeavier ? first : second;

    const int32_t gap = static_cast<int16_t>(crosswise.heading - ahead.heading);
    const uint32_t gapMagnitude = static_cast<uint16_t>(gap >= 0 ? gap : -gap);
    const float halfWidth = call::math_lerp_frac16(gapMagnitude, kNearWidth, kFarWidth);

    int32_t turn = static_cast<int16_t>(ahead.heading - crosswise.heading);
    if (turn > kQuarter) {
        turn = kHalf - turn;
    } else if (!(turn >= -kQuarter)) {
        turn = -kHalf - turn;
    }
    const int32_t quarterTurn = (turn < 0 ? turn + 3 : turn) >> 2;
    const uint32_t heading = static_cast<uint16_t>(crosswise.heading - quarterTurn);
    const PointXZ crossStart = along(static_cast<uint16_t>(heading + kThreeQuarterTurn), crosswise.targetX,
                                     crosswise.targetZ, halfWidth);
    const PointXZ crossEnd = along(static_cast<uint16_t>(heading + kQuarterTurn), crosswise.targetX,
                                   crosswise.targetZ, halfWidth);

    const float reach = weight_ratio(crosswise.weight, ahead.weight) * ahead.reach + kReachMargin;
    const PointXZ runStart = along(ahead.heading, load<float>(ahead.player + kPlayerX),
                                   load<float>(ahead.player + kPlayerZ), reach);
    const PointXZ runEnd = along(ahead.heading, runStart.x, runStart.z, kRunLength);

    PointXZ hit;
    if (call::math_segment_intersection(hit.x, hit.z, crossStart.x, crossStart.z, crossEnd.x, crossEnd.z, runStart.x,
                                        runStart.z, runEnd.x, runEnd.z) == 0)
        return 0;
    const float mismatch = std::fabs(distance(crossStart, hit) - distance(runStart, hit));
    return kRunLength > mismatch ? 1 : 0;
}

// player_pair_check_polar_and_intersection(player, other) -> 1 when the player's run cuts across the other. The other gets three short
// spokes around its target point (0.4 to either side of its heading, 0.05 behind); the player runs 0.8 from the point
// its weighted reach puts ahead of it (from its target point instead while the world's +14680 flag is set and the
// other's target kind is 0 or 1). A run that meets neither side spoke fails; one that misses the side-to-side line
// passes; otherwise it passes when the side line is crossed farther away than the spoke towards the back.
int32_t pair_check_a(uint32_t player, uint32_t other, ContextPointer context) {
    if (player == other) return 0;
    const Runner runner = pick_target(player), crossed = pick_target(other);

    if (call::player_role_check_0x11(other) == 1) return 0;
    if (load<float>(crossed.state + kStateUrgency) > load<float>(runner.state + kStateUrgency)) {
        const auto number = [](uint32_t record) {
            return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kPlayerNumber)));
        };
        if (call::player_pick_preferred(number(player), number(other)) == number(player)) return 0;
    }

    // The other's spokes.
    const auto spoke = [&](uint32_t turn, float length) {
        const uint32_t heading = load<uint32_t>(other + kPlayerHeading);
        return along(static_cast<uint16_t>(heading + turn), crossed.targetX, crossed.targetZ, length);
    };
    const PointXZ sideB = spoke(kThreeQuarterTurn, kFarWidth);
    const PointXZ sideA = spoke(kQuarterTurn, kFarWidth);
    const PointXZ behind = spoke(kHalfTurn, kBackLength);

    // The player's run.
    const float reach = weight_ratio(crossed.weight, runner.weight) * runner.reach + kReachMargin;
    constexpr uint32_t kWorldFlag14680 = 14680;
    const bool fromRunner =
        load<int8_t>(MatchContext(context).world() + kWorldFlag14680) == 1 && !(crossed.kind > 1);
    const PointXZ start =
        along(runner.heading, load<float>(player + kPlayerX), load<float>(player + kPlayerZ), reach);
    const PointXZ end = along(runner.heading, fromRunner ? start.x : runner.targetX,
                              fromRunner ? start.z : runner.targetZ, kRunLength);

    const auto meets = [&](const PointXZ& side) {
        return call::math_segment_hit_bool(start.x, start.z, end.x, end.z, behind.x, behind.z, side.x, side.z);
    };
    const int32_t meetsSideB = meets(sideB), meetsSideA = meets(sideA);
    if (meetsSideB == 0 && meetsSideA == 0) return 0;

    PointXZ sideHit, nearHit;
    if (call::math_segment_intersection(sideHit.x, sideHit.z, start.x, start.z, end.x, end.z, sideB.x, sideB.z,
                                        sideA.x, sideA.z) == 0)
        return 1;
    const PointXZ& side = meetsSideB == 1 ? sideB : sideA;
    call::math_segment_intersection(nearHit.x, nearHit.z, start.x, start.z, end.x, end.z, behind.x, behind.z, side.x,
                                    side.z);
    return distance(start, sideHit) > distance(start, nearHit) ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E3D12, player_pair_check_lerp_and_intersection, game::player::pair_check_b)
VS2_GAME_FUNCTION(0x0C0E3968, player_pair_check_polar_and_intersection, game::player::pair_check_a)
