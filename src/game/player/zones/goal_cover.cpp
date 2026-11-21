// Goal-cone cover for a defending player: the directions from the ball to the two ends of the team's goal mouth
// (the team record's points at x = 52.375 * +76, z = 3.485 * +64 / +68; that they are the goal posts is inferred from
// the 52.375 line and the use, not verified) span a cone. Of the two team-mates nearest to a point 4 ahead of the
// ball (along the team's +768 heading), one that stands inside the cone and blocks exactly one post's side leaves an
// open gap; the defender's target is where the gap's middle direction crosses the team's line at x = 51.2 * +76.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &a, &b, a0, b0, radius)
constexpr uint32_t kNearestMember = 0x0C0E1AA0;    // team_find_nearest_member(side, flag, x, z) -> player index
constexpr uint32_t kNearestExcept = 0x0C0E1B1A;    // team_find_nearest_excl1(side, except, flag, x, z) -> index
constexpr uint32_t kSegmentCross = 0x0C109D98;     // math_segment_intersection(&x, &z, x0, z0, x1, z1, x2, z2, x3, z3)

// Saved r8..r13, fr12..fr15 and pr, plus 132 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 4 * 4 + 4 + 132;
// Locals whose addresses go to the callees (x/z pairs; the gap points keep the original's odd pairing).
constexpr uint32_t kGapBZ = 0, kGapAZ = 4, kGapBX = 12, kGapAX = 16;
constexpr uint32_t kSideBX = 28, kSideBZ = 32, kSideAX = 36, kSideAZ = 40;
constexpr uint32_t kAheadX = 56, kAheadZ = 60;
constexpr uint32_t kCandidates = 124;  // the slot the nearest-member result goes to (pushed across that call)

// The match context (r14).
constexpr uint32_t kCtxDirection = 0;   // word: the direction routine (dx, dz) -> 16-bit angle
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxState = 8;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;  // word: the ball record (x +8, z +16)
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kStateHolder = 60;   // word: player index of the holder, -2 for none
constexpr int32_t kNoHolder = -2;

// The record handed in: +0 the defending player, +4 its AI record.
constexpr uint32_t kRecordPlayer = 0, kRecordAi = 4;
constexpr uint32_t kPlayerSide = 14;    // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;    // word: the AI record
constexpr uint32_t kAiDistance = 148;   // float: compared against 20.1 and 8 and between players
constexpr uint32_t kAiReachA = 248, kAiReachB = 252;  // floats: the holder's +252 must beat a candidate's +248

// The team record.
constexpr uint32_t kTeamEndBZ = 64, kTeamEndAZ = 68;  // floats: the two ends' z, in units of kMouthWidth
constexpr uint32_t kTeamSign = 76;      // float: the side's x sign (scales the mouth and cover lines)
constexpr uint32_t kTeamFlags = 740;    // word
constexpr uint32_t kTeamHeading = 768;  // word: angle of the point ahead of the ball
constexpr uint32_t kTeamFlagNoCover = 0x20;

constexpr float kMouthWidth = 0x1.be1478p+1f;  // 3.485 (0x405F0A3C)
constexpr float kMouthLine = 52.375f;
constexpr float kCoverLine = 0x1.999998p+5f;   // 51.2 (0x424CCCCC)
constexpr float kRayLength = 52.5f;
constexpr float kNearBall = 0x1.419998p+4f;    // 20.1 (0x41A0CCCC)
constexpr float kNearCandidate = 8.0f;
constexpr float kAheadDistance = 4.0f;
constexpr float kSideOffset = 0x1.333332p-2f;  // 0.3 (0x3E999999)
constexpr uint32_t kQuarterLeft = 16383, kQuarterRight = 49153;  // a quarter turn either way, one unit short

constexpr int32_t kCoverFromA = 0, kCoverFromB = 1, kNoCover = 4;

uint32_t ball(ContextPointer context) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
}

// The direction from the ball to (x, z), as the 16-bit angle the context's routine returns.
uint32_t direction_from_ball(ContextPointer context, float x, float z) {
    const uint32_t routine = load<uint32_t>(context.address + kCtxDirection);
    const uint32_t from = ball(context);
    const float dz = z - load<float>(from + kBallZ);
    const float dx = x - load<float>(from + kBallX);
    return call_game<uint32_t>(routine, dx, dz) & 0xFFFF;
}

// The signed difference of two angles, wrapped to 16 bits.
int32_t angle_delta(uint32_t to, uint32_t from) { return static_cast<int16_t>(to - from); }

// The size of a wrapped angle difference, taken to 16 bits (-32768 gives 32768).
int32_t angle_size(int32_t delta) { return static_cast<int32_t>(static_cast<uint32_t>(std::abs(delta)) & 0xFFFF); }

// Half that size: the half-width of the cone between two directions.
int32_t half_size(int32_t delta) { return angle_size(delta) >> 1; }

// The middle of two angles: from + their wrapped difference halved toward zero.
uint32_t middle(uint32_t from, uint32_t to) { return (from + angle_delta(to, from) / 2) & 0xFFFF; }

uint32_t player_ai(ContextPointer context, int32_t index) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxPlayers + 4 * index) + kPlayerAi);
}

// Casts a ray from the ball at `angle` and crosses it with the team's line (x = 51.2 * sign, as the degenerate
// segment from z = 0 to z = -0 the original passes). On a hit the crossing's z goes to `out`.
bool cross_cover_line(ContextPointer context, const GuestFrame& frame, uint32_t team, uint32_t angle,
                      uint32_t pointX, uint32_t pointZ, uint32_t out) {
    const float lineX = load<float>(team + kTeamSign) * kCoverLine;
    uint32_t from = ball(context);
    call_game<void>(kPolarOffset, angle, frame[pointX], frame[pointZ], load<float>(from + kBallX),
                    load<float>(from + kBallZ), kRayLength);
    from = ball(context);
    const int32_t hit = call_game<int32_t>(kSegmentCross, frame[pointX], frame[pointZ], load<float>(from + kBallX),
                                           load<float>(from + kBallZ), load<float>(frame[pointX]),
                                           load<float>(frame[pointZ]), lineX, 0.0f, lineX, -0.0f);
    if (hit == 0) return false;
    store<uint32_t>(out, load<uint32_t>(frame[pointZ]));
    return true;
}

}  // namespace

// ai_defend_target_point @0C0A17C2 (record, out) -> 0 or 1 when a cover point was found (the z of the crossing in
// `out`; 0 when the gap is on the +64 end's side, 1 on the +68 end's), 4 otherwise. Nothing is looked for without a
// holder, with the team's flag 0x20, or when the ball (|z|) or the defender (AI +148) is 20.1 or more away. A
// candidate counts when its AI +148 is under 8 and under the defender's, the holder's AI +252 beats its +248, and
// its direction from the ball lies strictly inside the cone; its sides are the points 0.3 to its left and right.
int32_t defend_target_point(uint32_t record, uint32_t out, ContextPointer context) {
    const uint32_t defender = load<uint32_t>(record + kRecordPlayer);
    const uint32_t defenderAi = load<uint32_t>(record + kRecordAi);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * load<int8_t>(defender + kPlayerSide));
    const GuestFrame frame(kFrameBytes);

    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    if (static_cast<int32_t>(load<uint32_t>(state + kStateHolder)) == kNoHolder) return kNoCover;
    if ((load<uint32_t>(team + kTeamFlags) & kTeamFlagNoCover) != 0) return kNoCover;
    if (!(kNearBall > std::fabs(load<float>(ball(context) + kBallZ)))) return kNoCover;
    if (!(kNearBall > load<float>(defenderAi + kAiDistance))) return kNoCover;

    const uint32_t holder = load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateHolder);
    const uint32_t holderAi = player_ai(context, static_cast<int32_t>(holder));
    const float endAZ = load<float>(team + kTeamEndAZ) * kMouthWidth;
    const float mouthX = load<float>(team + kTeamSign) * kMouthLine;
    const float endBZ = load<float>(team + kTeamEndBZ) * kMouthWidth;
    const uint32_t endA = direction_from_ball(context, mouthX, endAZ);
    const uint32_t endB = direction_from_ball(context, mouthX, endBZ);
    const uint32_t coneMiddle = middle(endA, endB);
    const int32_t coneHalf = half_size(angle_delta(endB, endA));

    {
        const uint32_t from = ball(context);
        call_game<void>(kPolarOffset, load<uint32_t>(team + kTeamHeading), frame[kAheadX], frame[kAheadZ],
                        load<float>(from + kBallX), load<float>(from + kBallZ), kAheadDistance);
    }
    int32_t candidates[2];
    {
        const PushedWords saved{frame[kCandidates]};
        candidates[0] = call_game<int32_t>(kNearestMember, int32_t{load<int8_t>(defender + kPlayerSide)}, int32_t{1},
                                           load<float>(frame[kAheadX]), load<float>(frame[kAheadZ]));
    }
    candidates[1] = call_game<int32_t>(kNearestExcept, int32_t{load<int8_t>(defender + kPlayerSide)}, candidates[0],
                                       int32_t{1}, load<float>(frame[kAheadX]), load<float>(frame[kAheadZ]));

    for (const int32_t index : candidates) {
        const uint32_t mate = load<uint32_t>(context.address + kCtxPlayers + 4 * index);
        const uint32_t mateAi = load<uint32_t>(mate + kPlayerAi);
        const float distance = load<float>(mateAi + kAiDistance);
        if (!(kNearCandidate > distance)) continue;
        if (!(load<float>(defenderAi + kAiDistance) > distance)) continue;
        if (!(load<float>(holderAi + kAiReachB) > load<float>(mateAi + kAiReachA))) continue;

        const uint32_t mateDirection =
            direction_from_ball(context, load<float>(mate + kPlayerX), load<float>(mate + kPlayerZ));
        if (!(coneHalf > angle_size(angle_delta(coneMiddle, mateDirection)))) continue;

        const uint32_t rightAngle = (mateDirection + kQuarterRight) & 0xFFFF;
        const uint32_t leftAngle = (mateDirection + kQuarterLeft) & 0xFFFF;
        call_game<void>(kPolarOffset, rightAngle, frame[kSideAX], frame[kSideAZ], load<float>(mate + kPlayerX),
                        load<float>(mate + kPlayerZ), kSideOffset);
        call_game<void>(kPolarOffset, leftAngle, frame[kSideBX], frame[kSideBZ], load<float>(mate + kPlayerX),
                        load<float>(mate + kPlayerZ), kSideOffset);
        const uint32_t sideA = direction_from_ball(context, load<float>(frame[kSideAX]), load<float>(frame[kSideAZ]));
        const uint32_t sideB = direction_from_ball(context, load<float>(frame[kSideBX]), load<float>(frame[kSideBZ]));
        const int32_t mateHalf = half_size(angle_delta(sideB, sideA));
        // The mate's width (between its two sides) reaches an end when the end is closer to its direction.
        const bool coversA = mateHalf > angle_size(angle_delta(endA, mateDirection));
        const bool coversB = mateHalf > angle_size(angle_delta(endB, mateDirection));

        if (coversA && !coversB) {
            // The mate closes the +68 end's side: aim at the middle of the gap between its left side and the +64 end.
            if (cross_cover_line(context, frame, team, middle(sideB, endB), kGapAX, kGapAZ, out)) return kCoverFromA;
        } else if (coversB && !coversA) {
            // The other way round: the gap between its right side and the +68 end.
            if (cross_cover_line(context, frame, team, middle(sideA, endA), kGapBX, kGapBZ, out)) return kCoverFromB;
        }
    }
    return kNoCover;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A17C2, ai_defend_target_point, game::player::defend_target_point)
