// Whether the runs of two players cross: each player's AI target point (from the target pick) and heading give a
// short segment, and the pair "meets" when the segments intersect at nearly the same distance from both.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRoleCheck = 0x0C0E4B7C;        // player_role_check_0x11(player) -> 1 for the excluded roles
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kLerpFraction = 0x0C10A02A;     // math_lerp_frac16(fraction, from, to) -> float
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, out a, out b, a, b, radius)
constexpr uint32_t kSegmentHit = 0x0C109D98;       // math_segment_intersection(out x, out z, 8 floats) -> 1 on a hit
constexpr uint32_t kSegmentsMeet = 0x0C109D76;     // math_segment_hit_bool(8 floats) -> non-zero when they meet
constexpr uint32_t kPickPreferred = 0x0C0E40D4;    // player_pick_preferred(number, number) -> the preferred number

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

// Stack locals of the original check b (the helpers write their results there): per player i (0, 1), at +4i.
namespace check_b {
constexpr uint32_t kFrameBytes = 160;  // six registers, fr12, fr15, pr and 31 words of locals
constexpr uint32_t kHitX = 0, kHitZ = 4;
constexpr uint32_t kEndX = 36, kEndZ = 28;      // far end of the segment
constexpr uint32_t kStartX = 52, kStartZ = 44;  // near end of the segment
constexpr uint32_t kDistance = 60;
constexpr uint32_t kReach = 68, kTargetZ = 76, kTargetX = 84, kWeight = 92, kHeading = 100, kState = 108;
constexpr uint32_t kPlayer = 116;
}  // namespace check_b

// Stack locals of the original check a: the player's run (start, end), the other's three short spokes (behind, two
// sides) and the two crossings, then per player i the copied target fields.
namespace check_a {
constexpr uint32_t kFrameBytes = 164;  // six registers, fr15, pr and 33 words of locals
constexpr uint32_t kRunStartX = 0, kRunStartZ = 4, kRunEndX = 8, kRunEndZ = 12;
constexpr uint32_t kBehindX = 20, kBehindZ = 24;
constexpr uint32_t kSideAX = 28, kSideAZ = 32;  // turned a quarter one way
constexpr uint32_t kSideBX = 36, kSideBZ = 40;  // turned a quarter the other way
constexpr uint32_t kOther = 44, kPlayerLocal = 48;
constexpr uint32_t kNearHitX = 52, kNearHitZ = 56;
constexpr uint32_t kSideHitX = 60, kSideHitZ = 64;
constexpr uint32_t kReach = 72, kTargetZ = 80, kTargetX = 88, kKind = 96, kWeight = 100, kHeading = 108;
constexpr uint32_t kState = 116, kPlayer = 124;
}  // namespace check_a

}  // namespace

// player_pair_check_lerp_and_intersection(player, other) -> 1 when the runs cross. The player with the lower target weight (the first on
// a tie) runs crosswise: a segment across its target point, half as wide as the gap between the two headings allows
// (0.16 to 0.4), turned a quarter of that gap towards the other's heading. The other runs 0.8 along its heading from
// the point its weighted reach puts ahead of it. They cross when the segments meet and the meeting point is within
// 0.8 of the same distance from both near ends.
int32_t pair_check_b(uint32_t player, uint32_t other) {
    using namespace check_b;
    const GuestFrame frame(kFrameBytes);
    if (other == player) return 0;
    if (call_game<int32_t>(kRoleCheck, other) == 1) return 0;

    const auto slot = [&](uint32_t base, int32_t i) { return frame[base + 4 * static_cast<uint32_t>(i)]; };
    store<uint32_t>(slot(kPlayer, 0), player);
    store<uint32_t>(slot(kPlayer, 1), other);
    for (int32_t i = 0; i < 2; ++i) {
        const uint32_t state = load<uint32_t>(load<uint32_t>(slot(kPlayer, i)) + kPlayerState);
        store<uint32_t>(slot(kState, i), state);
        call_game<void>(kPickTargetPoint, load<uint32_t>(slot(kPlayer, i)));
        const uint32_t picked = load<uint32_t>(slot(kState, i));
        store<uint32_t>(slot(kTargetX, i), load<uint32_t>(picked + kStateTargetX));
        store<uint32_t>(slot(kTargetZ, i), load<uint32_t>(picked + kStateTargetZ));
        store<uint32_t>(slot(kWeight, i), load<uint32_t>(picked + kStateTargetWeight));
        store<uint32_t>(slot(kReach, i), load<uint32_t>(picked + kStateTargetReach));
        store<uint32_t>(slot(kHeading, i), load<uint32_t>(picked + kStateTargetHeading));
    }

    // m runs crosswise, n along its heading.
    const bool firstHeavier = load<int32_t>(slot(kWeight, 0)) > load<int32_t>(slot(kWeight, 1));
    const int32_t m = firstHeavier ? 1 : 0, n = firstHeavier ? 0 : 1;

    const int32_t gap = static_cast<int16_t>(load<uint32_t>(slot(kHeading, m)) - load<uint32_t>(slot(kHeading, n)));
    const uint32_t gapMagnitude = static_cast<uint16_t>(gap >= 0 ? gap : -gap);
    const float halfWidth = call_game<float>(kLerpFraction, gapMagnitude, kNearWidth, kFarWidth);

    int32_t turn = static_cast<int16_t>(load<uint32_t>(slot(kHeading, n)) - load<uint32_t>(slot(kHeading, m)));
    if (turn > kQuarter) {
        turn = kHalf - turn;
    } else if (!(turn >= -kQuarter)) {
        turn = -kHalf - turn;
    }
    const int32_t quarterTurn = (turn < 0 ? turn + 3 : turn) >> 2;
    store<uint32_t>(slot(kHeading, m), static_cast<uint16_t>(load<uint32_t>(slot(kHeading, m)) - quarterTurn));
    const float targetX = load<float>(slot(kTargetX, m)), targetZ = load<float>(slot(kTargetZ, m));
    call_game<void>(kPolarOffset, static_cast<uint16_t>(load<uint32_t>(slot(kHeading, m)) + kThreeQuarterTurn),
                    slot(kStartX, m), slot(kStartZ, m), targetX, targetZ, halfWidth);
    call_game<void>(kPolarOffset, static_cast<uint16_t>(load<uint32_t>(slot(kHeading, m)) + kQuarterTurn),
                    slot(kEndX, m), slot(kEndZ, m), load<float>(slot(kTargetX, m)), load<float>(slot(kTargetZ, m)),
                    halfWidth);

    const int32_t weightM = load<int32_t>(slot(kWeight, m)), weightN = load<int32_t>(slot(kWeight, n));
    float ratio;
    if (weightN == weightM) {
        ratio = 1.0f;
    } else if (weightM == 0 || weightN == 0) {
        ratio = 0.0f;
    } else {
        ratio = static_cast<float>(weightM) / static_cast<float>(weightN);
    }
    const float reach = ratio * load<float>(slot(kReach, n)) + kReachMargin;
    const uint32_t runner = load<uint32_t>(slot(kPlayer, n));
    call_game<void>(kPolarOffset, load<uint32_t>(slot(kHeading, n)), slot(kStartX, n), slot(kStartZ, n),
                    load<float>(runner + kPlayerX), load<float>(runner + kPlayerZ), reach);
    call_game<void>(kPolarOffset, load<uint32_t>(slot(kHeading, n)), slot(kEndX, n), slot(kEndZ, n),
                    load<float>(slot(kStartX, n)), load<float>(slot(kStartZ, n)), kRunLength);

    const int32_t hit = call_game<int32_t>(
        kSegmentHit, frame[kHitX], frame[kHitZ], load<float>(slot(kStartX, m)), load<float>(slot(kStartZ, m)),
        load<float>(slot(kEndX, m)), load<float>(slot(kEndZ, m)), load<float>(slot(kStartX, n)),
        load<float>(slot(kStartZ, n)), load<float>(slot(kEndX, n)), load<float>(slot(kEndZ, n)));
    if (hit == 0) return 0;

    for (const int32_t i : {m, n}) {
        const float x = load<float>(slot(kStartX, i)), z = load<float>(slot(kStartZ, i));
        store<float>(slot(kDistance, i), distance(x, z, load<float>(frame[kHitX]), load<float>(frame[kHitZ])));
    }
    const float mismatch = std::fabs(load<float>(slot(kDistance, m)) - load<float>(slot(kDistance, n)));
    return kRunLength > mismatch ? 1 : 0;
}

// player_pair_check_polar_and_intersection(player, other) -> 1 when the player's run cuts across the other. The other gets three short
// spokes around its target point (0.4 to either side of its heading, 0.05 behind); the player runs 0.8 from the point
// its weighted reach puts ahead of it (from its target point instead while the world's +14680 flag is set and the
// other's target kind is 0 or 1). A run that meets neither side spoke fails; one that misses the side-to-side line
// passes; otherwise it passes when the side line is crossed farther away than the spoke towards the back.
int32_t pair_check_a(uint32_t player, uint32_t other, ContextPointer context) {
    using namespace check_a;
    const GuestFrame frame(kFrameBytes);
    const auto slot = [&](uint32_t base, int32_t i) { return frame[base + 4 * static_cast<uint32_t>(i)]; };
    const auto at = [&](uint32_t offset) { return load<float>(frame[offset]); };
    store<uint32_t>(frame[kPlayerLocal], player);
    store<uint32_t>(frame[kOther], other);
    if (load<uint32_t>(frame[kPlayerLocal]) == other) return 0;

    store<uint32_t>(slot(kPlayer, 0), load<uint32_t>(frame[kPlayerLocal]));
    store<uint32_t>(slot(kPlayer, 1), load<uint32_t>(frame[kOther]));
    for (int32_t i = 0; i < 2; ++i) {
        store<uint32_t>(slot(kState, i), load<uint32_t>(load<uint32_t>(slot(kPlayer, i)) + kPlayerState));
        call_game<void>(kPickTargetPoint, load<uint32_t>(slot(kPlayer, i)));
        const uint32_t picked = load<uint32_t>(slot(kState, i));
        store<uint32_t>(slot(kTargetX, i), load<uint32_t>(picked + kStateTargetX));
        store<uint32_t>(slot(kTargetZ, i), load<uint32_t>(picked + kStateTargetZ));
        store<uint32_t>(slot(kWeight, i), load<uint32_t>(picked + kStateTargetWeight));
        store<uint32_t>(slot(kReach, i), load<uint32_t>(picked + kStateTargetReach));
        store<uint32_t>(slot(kHeading, i), load<uint32_t>(picked + kStateTargetHeading));
        store<int8_t>(frame[kKind + static_cast<uint32_t>(i)], load<int8_t>(picked + kStateTargetKind));
    }

    if (call_game<int32_t>(kRoleCheck, load<uint32_t>(frame[kOther])) == 1) return 0;
    if (load<float>(load<uint32_t>(slot(kState, 1)) + kStateUrgency) >
        load<float>(load<uint32_t>(slot(kState, 0)) + kStateUrgency)) {
        const auto number = [&](uint32_t record) {
            return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kPlayerNumber)));
        };
        const uint32_t preferred = call_game<uint32_t>(kPickPreferred, number(load<uint32_t>(frame[kPlayerLocal])),
                                                       number(load<uint32_t>(frame[kOther])));
        if (preferred == number(load<uint32_t>(frame[kPlayerLocal]))) return 0;
    }

    // The other's spokes.
    const auto spoke = [&](uint32_t turn, uint32_t outX, uint32_t outZ, float length) {
        const uint32_t heading = load<uint32_t>(load<uint32_t>(slot(kPlayer, 1)) + kPlayerHeading);
        call_game<void>(kPolarOffset, static_cast<uint16_t>(heading + turn), frame[outX], frame[outZ],
                        load<float>(slot(kTargetX, 1)), load<float>(slot(kTargetZ, 1)), length);
    };
    spoke(kThreeQuarterTurn, kSideBX, kSideBZ, kFarWidth);
    spoke(kQuarterTurn, kSideAX, kSideAZ, kFarWidth);
    spoke(kHalfTurn, kBehindX, kBehindZ, kBackLength);

    // The player's run.
    const int32_t weight0 = load<int32_t>(slot(kWeight, 0)), weight1 = load<int32_t>(slot(kWeight, 1));
    float ratio;
    if (weight1 == weight0) {
        ratio = 1.0f;
    } else if (weight1 == 0 || weight0 == 0) {
        ratio = 0.0f;
    } else {
        ratio = static_cast<float>(weight1) / static_cast<float>(weight0);
    }
    const float reach = ratio * load<float>(slot(kReach, 0)) + kReachMargin;
    constexpr uint32_t kWorldFlag14680 = 14680;
    const bool fromRunner = load<int8_t>(MatchContext(context).world() + kWorldFlag14680) == 1 &&
                            !(static_cast<int32_t>(load<uint8_t>(frame[kKind + 1])) > 1);
    const uint32_t runner = load<uint32_t>(slot(kPlayer, 0));
    store<uint32_t>(frame[16], runner);
    call_game<void>(kPolarOffset, load<uint32_t>(slot(kHeading, 0)), frame[kRunStartX], frame[kRunStartZ],
                    load<float>(runner + kPlayerX), load<float>(runner + kPlayerZ), reach);
    const float fromX = fromRunner ? at(kRunStartX) : load<float>(slot(kTargetX, 0));
    const float fromZ = fromRunner ? at(kRunStartZ) : load<float>(slot(kTargetZ, 0));
    call_game<void>(kPolarOffset, load<uint32_t>(slot(kHeading, 0)), frame[kRunEndX], frame[kRunEndZ], fromX, fromZ,
                    kRunLength);

    const int32_t meetsSideB = call_game<int32_t>(kSegmentsMeet, at(kRunStartX), at(kRunStartZ), at(kRunEndX),
                                                  at(kRunEndZ), at(kBehindX), at(kBehindZ), at(kSideBX), at(kSideBZ));
    const int32_t meetsSideA = call_game<int32_t>(kSegmentsMeet, at(kRunStartX), at(kRunStartZ), at(kRunEndX),
                                                  at(kRunEndZ), at(kBehindX), at(kBehindZ), at(kSideAX), at(kSideAZ));
    if (meetsSideB == 0 && meetsSideA == 0) return 0;

    if (call_game<int32_t>(kSegmentHit, frame[kSideHitX], frame[kSideHitZ], at(kRunStartX), at(kRunStartZ),
                           at(kRunEndX), at(kRunEndZ), at(kSideBX), at(kSideBZ), at(kSideAX), at(kSideAZ)) == 0) {
        return 1;
    }
    const bool sideB = meetsSideB == 1;
    call_game<int32_t>(kSegmentHit, frame[kNearHitX], frame[kNearHitZ], at(kRunStartX), at(kRunStartZ), at(kRunEndX),
                       at(kRunEndZ), at(kBehindX), at(kBehindZ), at(sideB ? kSideBX : kSideAX),
                       at(sideB ? kSideBZ : kSideAZ));
    const float toNear = distance(at(kRunStartX), at(kRunStartZ), at(kNearHitX), at(kNearHitZ));
    const float toSide = distance(at(kRunStartX), at(kRunStartZ), at(kSideHitX), at(kSideHitZ));
    return toSide > toNear ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E3D12, player_pair_check_lerp_and_intersection, game::player::pair_check_b)
VS2_GAME_FUNCTION(0x0C0E3968, player_pair_check_polar_and_intersection, game::player::pair_check_a)
