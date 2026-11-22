// The step target of a player: the point (+464 x, +468 z, copied to +456 / +460) its motion heads for, taken from
// the player's per-step tables at the step index its position along the pitch gives.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStepAxis = 0x0C0C9896;  // player_step_axis(player, step) -> float

// Saved r10..r13, fr12..fr15 and pr, plus 12 bytes of locals.
constexpr uint32_t kFrameBytes = 4 * 4 + 4 * 4 + 4 + 12;

constexpr uint32_t kCtxModeRecord = 52, kModeKind = 16;  // s16 match mode
constexpr int16_t kModeAway = 5, kModeTargets = 7;

// The record handed in (the play record of the set-up the player belongs to).
constexpr uint32_t kRecordTeam = 8, kRecordOtherTeam = 9;  // u8: team indices
constexpr uint32_t kRecordX = 28;                          // float: position along the pitch
constexpr uint32_t kRecordReach = 52;                      // float: scale of the other team's direction
constexpr uint32_t kRecordHeading = 60;                    // u16: binary angle

// The AI record (r5) and its player.
constexpr uint32_t kAiSide = 14;  // s8: team index
constexpr uint32_t kPlayerMode = 17;  // s8: zero takes both coordinates from the tables
constexpr uint32_t kPlayerOwnX = 280, kPlayerOwnZ = 324;      // 11 floats each: own team's step tables
constexpr uint32_t kPlayerOtherX = 368, kPlayerOtherZ = 412;  // 11 floats each: the other team's
constexpr uint32_t kPlayerTargetX = 464, kPlayerTargetZ = 468;  // floats
constexpr uint32_t kPlayerPreviousX = 456, kPlayerPreviousZ = 460;

// A team record.
constexpr uint32_t kTeamScale = 52;                  // float
constexpr uint32_t kTeamBandBeyond = 60, kTeamBandWithin = 61;  // s8
constexpr uint32_t kTeamDirectionX = 72, kTeamDirectionZ = 76;  // floats

constexpr float kLineDistance = 52.5f;
constexpr float kStepDivisor = 10.0f;
constexpr float kBandFar = 26.92f, kBandNear = 18.035f;
constexpr float kNearReach = 11.15f;
constexpr float kMinSquared = 0x1.ad7f28p-24f;     // 1e-7 (0x33D6BF94)
constexpr float kAreaBand = 0x1.487aep+5f;         // 41.06 (0x42243D70)
constexpr float kAreaDepth = 0x1.587aep+5f;        // 43.06 (0x422C3D70)
constexpr int8_t kBandMarker = 3;
constexpr int32_t kLastStep = 10;
// The original leaves the last record offset it used (460) in r0; its callers pass r0 on as their own result.
constexpr int32_t kResidualResult = 460;

}  // namespace

// The step index is the integer part of scale * (52.5 * scale + x) / 10 (scale = the team's
// +52; x = the given x, or the record's x in mode 5 for a player not of the playing team), +2 for the playing team,
// -2 or -1 for the other one by its band byte; in mode 7 a player of the other team (+9) takes 0, 1 or 2 from that
// team's bands at 26.92 / 18.035 / 0. The index (clamped to 0..10) selects the target from the player's tables (its z
// from player_step_axis when +17 is set). In mode 7 with +17 set, a target within 11.15 of the given point is pushed
// out along the record's heading, and for a player of the other team a target beyond both of that team's area bands
// is moved to 43.06 along its direction plus a random lateral offset.
int32_t player_set_step_target(uint32_t record, uint32_t ai, float x, float z, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(ai + kAiSide));
    const uint32_t other = ctx.team(load<uint8_t>(record + kRecordOtherTeam));
    const uint32_t player = load<uint32_t>(ai + Player::kTeamPointer);
    const auto mode = [context] { return load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeKind); };
    const auto side_is = [ai, record](uint32_t teamOffset) {
        return static_cast<int32_t>(load<int8_t>(ai + kAiSide)) ==
               static_cast<int32_t>(load<uint8_t>(record + teamOffset));
    };
    // The band byte of `teamRecord` for a position beyond (or not) a band.
    const auto band = [](uint32_t teamRecord, bool beyond) {
        return beyond ? load<int8_t>(teamRecord + kTeamBandBeyond) : load<int8_t>(teamRecord + kTeamBandWithin);
    };

    const float baseX = mode() == kModeAway && !side_is(kRecordTeam) ? load<float>(record + kRecordX) : x;
    const float scale = load<float>(team + kTeamScale);
    uint32_t step = op_ftrc(scale * (kLineDistance * scale + baseX) / kStepDivisor);
    if (side_is(kRecordTeam)) {
        step += 2;
    } else {
        step -= band(team, load<float>(record + kRecordX) > 0.0f) == kBandMarker ? 2 : 1;
    }
    if (mode() == kModeTargets && side_is(kRecordOtherTeam)) {
        if (band(other, load<float>(record + kRecordX) > load<float>(other + kTeamDirectionZ) * kBandFar) ==
            kBandMarker) {
            step = 0;
        } else if (band(other, load<float>(record + kRecordX) > load<float>(other + kTeamDirectionZ) * kBandNear) ==
                   kBandMarker) {
            step = 1;
        } else if (band(other, load<float>(record + kRecordX) > 0.0f) == kBandMarker) {
            step = 2;
        }
    }
    const int32_t index = static_cast<int8_t>(step);
    const int32_t clamped = index < 0 ? 0 : index > kLastStep ? kLastStep : index;
    const uint32_t column = 4 * static_cast<uint32_t>(clamped);

    const GuestFrame frame(kFrameBytes);
    float targetX, targetZ;
    if (load<int8_t>(player + kPlayerMode) == 0) {
        const bool own = side_is(kRecordTeam);
        const float teamScale = load<float>(team + kTeamScale);
        targetX = teamScale * load<float>(player + (own ? kPlayerOwnX : kPlayerOtherX) + column);
        targetZ = teamScale * load<float>(player + (own ? kPlayerOwnZ : kPlayerOtherZ) + column);
    } else {
        const float value = load<float>(player + (side_is(kRecordTeam) ? kPlayerOwnX : kPlayerOtherX) + column);
        targetX = load<float>(team + kTeamScale) * value;
        targetZ = call_game<float>(kStepAxis, player, clamped);
    }

    if (mode() == kModeTargets && load<int8_t>(player + kPlayerMode) != 0) {
        // Distance from the given point to the target (0 when practically equal).
        const auto distance = [](float dx, float dz) {
            const float squared = dz * dz + dx * dx;
            return kMinSquared > squared ? 0.0f : std::sqrt(squared);
        };
        if (kNearReach > distance(x - targetX, z - targetZ)) {
            const math::SineCosine heading = math::fsca_sin_cos(load<uint16_t>(record + kRecordHeading));
            const float pointX = kNearReach * heading.sin + x;
            const float pointZ = kNearReach * heading.cos + z;
            const float push = distance(pointX - targetX, pointZ - targetZ);
            targetX = push * heading.sin + targetX;
            targetZ = push * heading.cos + targetZ;
        }
        if (side_is(kRecordOtherTeam) &&
            band(other, targetX > load<float>(other + kTeamDirectionZ) * load<float>(record + kRecordReach)) ==
                kBandMarker &&
            band(other, targetX > load<float>(other + kTeamDirectionZ) * kAreaBand) == kBandMarker) {
            // The two direction floats are kept on the stack across the random call, as the original does.
            const PushedWords saved{load<uint32_t>(other + kTeamDirectionZ), load<uint32_t>(other + kTeamDirectionX)};
            const float random = call_game<float>(refs::kRandomAbs);
            const float directionX = load<float>(saved[0]);
            const float directionZ = load<float>(saved[4]);
            targetX = kAreaDepth * directionZ + directionX * random * 2.0f;
        }
    }

    store<float>(player + kPlayerTargetX, targetX);
    store<float>(player + kPlayerTargetZ, targetZ);
    store<uint32_t>(player + kPlayerPreviousX, load<uint32_t>(player + kPlayerTargetX));
    store<uint32_t>(player + kPlayerPreviousZ, load<uint32_t>(player + kPlayerTargetZ));
    return kResidualResult;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F263C, player_set_step_target, game::player::player_set_step_target)
