// A target point ahead of a player towards the goal the team attacks. A lateral target is derived from the
// player's lateral position (+1144) and the offset 3.785 on the player's side of the centre line (the bands are
// wider when the AI's +252 is 1); the player's facing ray (the profile's angle +660, from the player's position) is
// then cut with the line x = 36.07 .. 62.5 (times the team's direction) at that lateral target, and the crossing is
// pulled back to x = 49.75 (presumably the goal line) when it lies beyond it and the direction to that point stays
// within about 22.5 degrees of the facing. The caller's use (ball code, tentatively the kick vector) is not
// established further.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;          // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kSegmentIntersection = 0x0C109D98;  // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0

// Saved r12, r13, fr12..fr15 and pr, plus 60 bytes of locals.
constexpr uint32_t kFrameBytes = 2 * 4 + 4 * 4 + 4 + 60;
// Locals the callees write.
constexpr uint32_t kLocalCrossZ = 0;     // float: lateral target; the intersection's z
constexpr uint32_t kLocalCrossX = 4;     // float: the intersection's x
constexpr uint32_t kLocalPulledX = 8, kLocalPulledZ = 12;  // floats: the point pulled back to the goal line
constexpr uint32_t kLocalRayX = 16, kLocalRayZ = 20;       // floats: far end of the facing ray

constexpr uint32_t kAiMode = 252;           // word: 1 selects the wider bands
constexpr uint32_t kPlayerSide = 14;        // s8: index of the player's team record in the match context
constexpr uint32_t kPlayerX = 1136;         // float: position along the pitch
constexpr uint32_t kPlayerZ = 1144;         // float: lateral position
constexpr uint32_t kProfileFacing = 660;    // word: facing angle (16-bit binary angle)
constexpr uint32_t kTeamDirection = 72;     // float: +1 or -1, the direction the team attacks

constexpr float kPostOffset = 0x1.e47aep+1f;      // 3.785
constexpr float kNearBand = 0x1.233332p+4f;       // 18.2
constexpr float kFarBand = 30.215f;
constexpr float kNearBandWide = 0x1.7e28f4p+4f;   // 23.885
constexpr float kFarBandWide = 37.785f;
constexpr float kAreaStart = 36.07f;     // x of the near end of the line across the goal area (times the direction)
constexpr float kAreaEnd = 62.5f;        // x of its far end
constexpr float kGoalLine = 49.75f;      // x of the goal line
constexpr float kRayLength = 100.0f;
constexpr float kMinDistanceSq = 0x1.ad7f28p-24f;  // 1e-7
constexpr int32_t kMaxTurn = 4095;       // binary angle units (about 22.5 degrees)

}  // namespace

// Writes the aim point to `outX` / `outZ` and returns 1, or returns 0 (outputs untouched) when the facing ray does
// not cross the goal area or the goal-line point lies too far off the facing.
int32_t goal_line_target(uint32_t ai, uint32_t player, uint32_t outX, uint32_t outZ, ContextPointer context) {
    const MatchContext match(context);
    const uint32_t team = match.team(load<int8_t>(player + kPlayerSide));
    const float sideSign = load<float>(player + kPlayerZ) > 0.0f ? 1.0f : -1.0f;
    const uint32_t profile = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t facing = load<uint32_t>(profile + kProfileFacing);
    const int8_t directionByte = static_cast<int8_t>(op_ftrc(load<float>(team + kTeamDirection)));

    const float postZ = sideSign * kPostOffset;
    const bool wide = load<uint32_t>(ai + kAiMode) == 1;
    const float baseZ = wide ? -postZ : postZ;
    const float nearBand = wide ? kNearBandWide : kNearBand;
    const float farBand = wide ? kFarBandWide : kFarBand;
    const float distance = std::fabs(load<float>(player + kPlayerZ) - baseZ);

    const GuestFrame frame(kFrameBytes);
    const uint32_t angleRoutine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const float zero = 0.0f;
    // Within the near band or beyond the far band the target lies that far from the player along the cosine of the
    // direction (0, -z); in between it is the side offset itself. (dx is the player's x minus itself, which is 0
    // for finite positions and NaN otherwise.)
    float targetZ = baseZ;
    if (nearBand > distance) {
        const float z = load<float>(player + kPlayerZ);
        const float x = load<float>(player + kPlayerX);
        const uint32_t angle = call_game<uint32_t>(angleRoutine, x - x, -z + zero) & 0xFFFF;
        targetZ = load<float>(player + kPlayerZ) + math::fsca_sin_cos(angle).cos * nearBand;
    } else if (distance > farBand) {
        const float z = load<float>(player + kPlayerZ);
        const float x = load<float>(player + kPlayerX);
        const uint32_t angle = call_game<uint32_t>(angleRoutine, x - x, -z + zero) & 0xFFFF;
        targetZ = load<float>(player + kPlayerZ) + math::fsca_sin_cos(angle).cos * farBand;
    }
    store<float>(frame[kLocalCrossZ], targetZ);

    const float direction = static_cast<float>(directionByte);
    const float areaEndX = direction * kAreaEnd;
    const float areaStartX = direction * kAreaStart;
    call_game<void>(kPolarOffset, facing, frame[kLocalRayX], frame[kLocalRayZ], load<float>(player + kPlayerX),
                    load<float>(player + kPlayerZ), kRayLength);
    const float lineZ = load<float>(frame[kLocalCrossZ]);
    if (call_game<uint32_t>(kSegmentIntersection, frame[kLocalCrossX], frame[kLocalCrossZ], areaStartX, lineZ, areaEndX,
                            lineZ, load<float>(player + kPlayerX), load<float>(player + kPlayerZ),
                            load<float>(frame[kLocalRayX]), load<float>(frame[kLocalRayZ])) == 0) {
        return 0;
    }

    const float goalLineX = direction * kGoalLine;
    if (!(std::fabs(load<float>(frame[kLocalCrossX])) > std::fabs(goalLineX))) {
        store<float>(outX, load<float>(frame[kLocalCrossX]));
        store<float>(outZ, load<float>(frame[kLocalCrossZ]));
        return 1;
    }

    // Beyond the goal line: aim at the goal-line point at the crossing's z instead, unless that turns too far.
    const float dz = load<float>(frame[kLocalCrossZ]) - load<float>(player + kPlayerZ);
    const uint32_t toGoal =
        call_game<uint32_t>(load<uint32_t>(context.address), goalLineX - load<float>(player + kPlayerX), dz) & 0xFFFF;
    const int32_t turn = static_cast<int16_t>(facing - toGoal);
    if (static_cast<int32_t>(static_cast<uint16_t>(turn < 0 ? -turn : turn)) >= kMaxTurn) return 0;

    const float playerX = load<float>(player + kPlayerX);
    const float offX = playerX - goalLineX;
    const float offZ = load<float>(player + kPlayerZ) - load<float>(frame[kLocalCrossZ]);
    const float offZSq = offZ * offZ;
    float radius = 0.0f;
    if (!(kMinDistanceSq > offX * offX + offZSq)) {
        radius = std::sqrt((playerX - goalLineX) * (playerX - goalLineX) + offZSq);
    }
    call_game<void>(kPolarOffset, toGoal, frame[kLocalPulledX], frame[kLocalPulledZ], load<float>(player + kPlayerX),
                    load<float>(player + kPlayerZ), radius);
    store<float>(outX, load<float>(frame[kLocalPulledX]));
    store<float>(outZ, load<float>(frame[kLocalPulledZ]));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B3E90, ball_goal_line_target, game::player::goal_line_target)
