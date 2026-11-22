// The points a team action record (the action state of a set-piece sequence, see player_init_action_state
// 0C0F5714) gives each player: the AI record's direct point (+0x1D0/+0x1D4) and held point (+0x1C8/+0x1CC), or a
// step target, an action event or a new slot state.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset = 0x0C0E4EF8;     // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kSetStepTarget = 0x0C0F263C;   // player_set_step_target(action, player, x, z)
constexpr uint32_t kRecordEvent = 0x0C0F2990;     // player_action_record_event(action, player, entry)
constexpr uint32_t kSetActionSlot = 0x0C09CB96;   // player_set_action_slot(controller, slot)
constexpr uint32_t kSeekPosition = 0x0C0A4752;    // ai_seek_position_step(controller)
constexpr uint32_t kClassifyPose = 0x0C0E16C0;    // player_classify_pose_flags(team index, &out) -> s8
constexpr uint32_t kLerpFrac16 = 0x0C10A02A;      // math_lerp_frac16(fraction, from, to) -> float
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;    // rand_float_abs() -> 0..1
constexpr uint32_t kActionTargetPlay = 0x0C0F3774;  // (action, player): the designated player's own play

// The team action record (first argument).
constexpr uint32_t kActionTeam = 8;               // u8: index into MatchContext::team
constexpr uint32_t kActionSpotX = 28, kActionSpotZ = 32;    // floats: the action's spot
constexpr uint32_t kActionPointX = 36, kActionPointZ = 40;  // floats: a second point (the target area)
constexpr uint32_t kActionSpread = 44;            // float: widens the roll of a player's slot state
constexpr uint32_t kActionDirection = 60;         // u16: binary angle
constexpr uint32_t kActionDistance = 92;          // float
constexpr uint32_t kActionEntries = 236;          // 11 words by player number: event entries, -2 none
constexpr uint32_t kActionSlotModes = 280;        // 11 words by player number
constexpr uint32_t kActionSlotStates = 324;       // 11 bytes by player number
constexpr uint32_t kActionBonusNumber = 335;      // s8: the player number whose rolled state gets +3
constexpr uint32_t kActionDesignated = 340;       // s8: slot of the player that plays the target area, -2 none

// The player, its AI record and the team record.
constexpr uint32_t kPlayerSlot = 12, kPlayerNumber = 13, kPlayerTeam = 14;  // s8
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiBusy = 17;                  // s8
constexpr uint32_t kHeldX = 456, kHeldZ = 460, kDirectX = 464, kDirectZ = 468;  // floats of the AI record
constexpr uint32_t kTeamSideA = 58, kTeamSideB = 59;      // s8: post index for z > 0 / otherwise
constexpr uint32_t kTeamPlayA = 60, kTeamPlayB = 61;      // s8: 2 hands the player to the target play
constexpr uint32_t kTeamPosts = 64;               // floats: the posts' z in half goal widths
constexpr uint32_t kTeamAttack = 72;              // float: +1 or -1, the direction the team attacks
constexpr uint32_t kTeamFrontX = 744, kTeamFrontZ = 748;  // floats: a point in front of the goal
constexpr uint32_t kTeamFirstTaker = 792;         // word: slot of the action's taker
constexpr uint32_t kCtxControllers = 84;          // context: controller pointers by team index
constexpr uint32_t kWorldBall = 14488;            // word of the world record: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;

constexpr uint32_t kSlotIdle = 11;                // player_set_action_slot: the idle slot
constexpr uint32_t kRollMode = 1;
constexpr uint32_t kNoEntry = static_cast<uint32_t>(-2);
constexpr int8_t kNoDesignated = -2;
constexpr uint32_t kHalfTurn = 32768;
constexpr uint32_t kQuarterTurn = 16384, kThreeQuarterTurn = 49152;

constexpr float kHalf = 0.5f;
constexpr float kHeldDistance = 2.0f;
constexpr float kSideDistance = 5.0f;             // also the z band of the goal-mouth point
constexpr float kCentralX = 46.5f;
constexpr float kHalfGoalWidth = 0x1.d47aep+1f;   // 3.66 (0x406A3D70)
constexpr float kHalfPitchLength = 52.5f;
constexpr float kTinySquare = 0x1.ad7f28p-24f;    // 1e-7 (0x33D6BF94)
constexpr float kQuarterTurnF = 0x1.fffffep+13f;  // 16383.999 (0x467FFFFF)
constexpr float kNearAtSide = 40.0f;
constexpr float kSpreadDivisor = 12.0f;

constexpr uint32_t kFrameBytes = 68;              // r8..r13, fr12..fr15, pr and 24 bytes of locals
constexpr uint32_t kLocalSideX = 0, kLocalSideZ = 4;      // out point of the side offsets
constexpr uint32_t kLocalPointX = 8, kLocalPointZ = 12;   // out point of the taker's offsets
constexpr uint32_t kLocalPose = 16;               // out word of player_classify_pose_flags
constexpr uint32_t kLocalTurn = 20;

uint32_t number_offset(uint32_t player) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
}

void set_step_target(uint32_t action, uint32_t player) {
    call_game<void>(kSetStepTarget, action, player, load<float>(action + kActionSpotX),
                    load<float>(action + kActionSpotZ));
}

// The team's play byte for the spot's half (+60 when the spot's x is positive, else +61): 2 hands the player to the
// designated play routine, anything else gives it a step target.
void play_or_step(uint32_t action, uint32_t player, uint32_t team) {
    const uint32_t playByte = 0.0f < load<float>(action + kActionSpotX) ? kTeamPlayA : kTeamPlayB;
    if (load<int8_t>(team + playByte) == 2) {
        call_game<void>(kActionTargetPlay, action, player);
    } else {
        set_step_target(action, player);
    }
}

void set_direct_and_held(uint32_t ai, float x, float z) {
    store<float>(ai + kDirectX, x);
    store<float>(ai + kDirectZ, z);
    store<float>(ai + kHeldX, load<float>(ai + kDirectX));
    store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
}

// An idle team-mate waits in front of the goal: x is the team's front point moved half the attack direction; z is
// the front point's z, except with the ball at least 46.5 out along x and within the goal mouth's z (|z| <= 3.66):
// then it is minus the post (picked by the sign of the ball's z) times 5 - |ball z|.
void wait_in_front_of_goal(ContextPointer context, uint32_t ai, uint32_t team) {
    const uint32_t ball = load<uint32_t>(MatchContext(context).world() + kWorldBall);
    if (kCentralX > std::fabs(load<float>(ball + kBallX)) ||
        std::fabs(load<float>(load<uint32_t>(MatchContext(context).world() + kWorldBall) + kBallZ)) >
            kHalfGoalWidth) {
        store<float>(ai + kDirectX, kHalf * load<float>(team + kTeamAttack) + load<float>(team + kTeamFrontX));
        store<float>(ai + kDirectZ, load<float>(team + kTeamFrontZ));
    } else {
        const uint32_t world = MatchContext(context).world();
        const float depth = kSideDistance - std::fabs(load<float>(load<uint32_t>(world + kWorldBall) + kBallZ));
        const uint32_t sideByte =
            load<float>(load<uint32_t>(world + kWorldBall) + kBallZ) > 0.0f ? kTeamSideA : kTeamSideB;
        const int32_t postIndex = load<int8_t>(team + sideByte);
        const uint32_t post = team + kTeamPosts + 4 * static_cast<uint32_t>(postIndex);
        const float z = load<float>(post) * depth;
        store<float>(ai + kDirectX, kHalf * load<float>(team + kTeamAttack) + load<float>(team + kTeamFrontX));
        store<float>(ai + kDirectZ, -z);
    }
    store<float>(ai + kHeldX, load<float>(ai + kDirectX));
    store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
}

// The designated player (+340): when the target point is close enough to the goal for its angle off the goal line,
// it goes 5 units to one side of the point (which side from the pose flags, or the post for the point's z), then
// 5 units back along the goal's direction; otherwise it plays the point itself and the designation is cleared.
void designated_player(const GuestFrame& frame, ContextPointer context, uint32_t action, uint32_t player,
                       uint32_t ai, uint32_t team) {
    const float goalX = load<float>(team + kTeamAttack) * kHalfPitchLength;
    // The original adds 0 to -z and -0 to z (bit-exact no-ops except for the sign of a zero).
    const float fromPointX = goalX - load<float>(action + kActionPointX);
    const float fromPointZ = -load<float>(action + kActionPointZ) + 0.0f;
    const uint32_t toGoal = static_cast<uint16_t>(context_angle(context, fromPointX, fromPointZ));

    const float dz = load<float>(action + kActionPointZ) + -0.0f;
    const float dx = load<float>(action + kActionPointX) - load<float>(team + kTeamAttack) * kHalfPitchLength;
    float distance;
    if (kTinySquare > dx * dx + dz * dz) {
        distance = 0.0f;
    } else {
        store<float>(frame[0] - 4, dx);   // the original spills dx below its frame while summing the squares
        distance = std::sqrt(dx * dx + dz * dz);
    }

    const int32_t lineAngle = static_cast<int32_t>(op_ftrc(-(load<float>(team + kTeamAttack) * kQuarterTurnF)));
    const int32_t turn = static_cast<int16_t>(static_cast<uint32_t>(lineAngle) - toGoal);
    store<uint32_t>(frame[kLocalTurn], static_cast<uint32_t>(turn));
    const uint32_t turnSize = static_cast<uint16_t>(turn < 0 ? -turn : turn);
    const float reach = call_game<float>(kLerpFrac16, turnSize, kNearAtSide, 0.0f);
    if (!(reach > distance)) {
        play_or_step(action, player, team);
        store<int8_t>(action + kActionDesignated, kNoDesignated);
        return;
    }

    float side;
    const uint32_t teamIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(action + kActionTeam)));
    if (static_cast<int8_t>(call_game<int32_t>(kClassifyPose, teamIndex, frame[kLocalPose])) != 0) {
        const uint32_t pose = static_cast<uint16_t>(load<uint32_t>(frame[kLocalPose]));
        const bool facingBack = static_cast<int32_t>(pose) > static_cast<int32_t>(kQuarterTurn) &&
                                !(static_cast<int32_t>(pose) >= static_cast<int32_t>(kThreeQuarterTurn));
        const bool firstTeam = load<int8_t>(action + kActionTeam) == 0;
        side = facingBack == firstTeam ? 1.0f : -1.0f;
    } else {
        const uint32_t sideByte = load<float>(action + kActionPointZ) > 0.0f ? kTeamSideA : kTeamSideB;
        side = load<int8_t>(team + sideByte) == 0 ? 1.0f : -1.0f;
    }
    const uint32_t sideAngle = static_cast<uint16_t>(op_ftrc(side * kQuarterTurnF) + toGoal);
    call_game<void>(kPolarOffset, sideAngle, frame[kLocalSideX], frame[kLocalSideZ],
                    load<float>(action + kActionPointX), load<float>(action + kActionPointZ), kSideDistance);
    call_game<void>(kPolarOffset, static_cast<uint32_t>(static_cast<uint16_t>(toGoal + kHalfTurn)),
                    frame[kLocalSideX], frame[kLocalSideZ], load<float>(frame[kLocalSideX]),
                    load<float>(frame[kLocalSideZ]), kSideDistance);
    set_direct_and_held(ai, load<float>(frame[kLocalSideX]), load<float>(frame[kLocalSideZ]));
}

// A busy player of the other team: mode 1 rolls the slot state (2, 3 or 1 from a random 0..spread/12+0.5,
// plus 3 for the bonus number); otherwise the player's event entry is recorded, or it gets a step target when it
// has none.
void other_team_busy(uint32_t action, uint32_t player) {
    const uint32_t number = number_offset(player);
    if (load<uint32_t>(action + kActionSlotModes + 4 * number) == kRollMode) {
        const float random = call_game<float>(kRandFloatAbs);
        const float range = load<float>(action + kActionSpread) / kSpreadDivisor + kHalf;
        const uint32_t roll = op_ftrc(random * range);
        const int8_t state = roll == 0 ? 2 : (roll == 1 ? 3 : 1);
        store<int8_t>(action + kActionSlotStates + number_offset(player), state);
        if (load<int8_t>(action + kActionBonusNumber) == load<int8_t>(player + kPlayerNumber)) {
            const uint32_t slot = action + kActionSlotStates + number_offset(player);
            store<int8_t>(slot, static_cast<int8_t>(load<int8_t>(slot) + 3));
        }
        return;
    }
    if (load<uint32_t>(action + kActionEntries + 4 * number_offset(player)) == kNoEntry) {
        set_step_target(action, player);
        return;
    }
    call_game<void>(kRecordEvent, action, player, load<uint32_t>(action + kActionEntries + 4 * number_offset(player)));
}

}  // namespace

// player_action_assign_points @0C0F32A8: gives the player its part in the team action.
// Players of the action's team: the taker (team word +792) gets its direct point along the action's direction at
// the action's distance from the spot and its held point 2 units along it. An idle team-mate waits in front of the
// goal; a busy one plays the target area when it is the designated player (+340), otherwise the team's play byte
// decides between the designated play routine (0C0F3774) and a step target.
// Players of the other team get their slot state cleared; an idle one gets a step target and its controller is
// put in the idle slot and stepped, a busy one goes through other_team_busy.
void action_assign_points(uint32_t action, uint32_t player, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t teamIndex = load<int8_t>(player + kPlayerTeam);
    const uint32_t team = ctx.team(teamIndex);

    if (static_cast<int32_t>(load<uint8_t>(action + kActionTeam)) != teamIndex) {
        store<int8_t>(action + kActionSlotStates + number_offset(player), 0);
        if (load<int8_t>(ai + kAiBusy) != 0) {
            other_team_busy(action, player);
            return;
        }
        const int32_t controllerIndex = load<int8_t>(player + kPlayerTeam);
        const uint32_t controller =
            load<uint32_t>(context.address + kCtxControllers + 4 * static_cast<uint32_t>(controllerIndex));
        set_step_target(action, player);
        call_game<void>(kSetActionSlot, controller, kSlotIdle);
        call_game<void>(kSeekPosition, controller);
        return;
    }

    const uint32_t actionTeam = ctx.team(load<uint8_t>(action + kActionTeam));
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    if (load<uint32_t>(actionTeam + kTeamFirstTaker) == slot) {
        const auto along = [&](float radius) {
            call_game<void>(kPolarOffset, static_cast<uint32_t>(load<uint16_t>(action + kActionDirection)),
                            frame[kLocalPointX], frame[kLocalPointZ], load<float>(action + kActionSpotX),
                            load<float>(action + kActionSpotZ), radius);
        };
        along(load<float>(action + kActionDistance));
        store<float>(ai + kDirectX, load<float>(frame[kLocalPointX]));
        store<float>(ai + kDirectZ, load<float>(frame[kLocalPointZ]));
        along(kHeldDistance);
        store<float>(ai + kHeldX, load<float>(frame[kLocalPointX]));
        store<float>(ai + kHeldZ, load<float>(frame[kLocalPointZ]));
        return;
    }

    if (load<int8_t>(ai + kAiBusy) == 0) {
        wait_in_front_of_goal(context, ai, team);
        return;
    }
    if (load<int8_t>(action + kActionDesignated) == load<int8_t>(player + kPlayerSlot)) {
        designated_player(frame, context, action, player, ai, team);
        return;
    }
    play_or_step(action, player, team);
}


namespace {

constexpr uint32_t kStepAxis = 0x0C0C9896;        // player_step_axis(ai, level) -> float
constexpr uint32_t kTanU16 = 0x0C027970;          // math_tan_u16(angle) -> float
constexpr uint32_t kInViewBand = 0x0C1099AA;      // math_point_in_view_band(angle, x, z, x0, z0, near, far, width)

constexpr uint32_t kTeamSupportScale = 52;        // float: scales the AI's per-level x
constexpr uint32_t kTeamSupportMode = 181;        // s8: 0 and 1 add part of the spot's depth to the x
constexpr uint32_t kTeamPostLeanA = 64, kTeamPostLeanB = 68;  // floats: the z lean out of the shot cone
constexpr uint32_t kTeamTargetX = 752, kTeamTargetZ = 756;    // floats: the action team's target (goal centre)
constexpr uint32_t kAiLevelX = 280;               // floats by level (0..10): the support x
constexpr int8_t kTeamPlayAhead = 3;

constexpr int32_t kTopLevel = 10;
constexpr float kDeepX = 0x1.aeb852p+4f;          // 26.92 (0x41D75C29)
constexpr float kMiddleX = 0x1.208f5cp+4f;        // 18.035 (0x419047AE)
constexpr float kDepthShareA = 0x1.333332p-2f;    // 0.3 (0x3E999999)
constexpr float kDepthShareB = 0x1.333332p-3f;    // 0.15 (0x3E199999)
constexpr float kNoExtraX = 0x1.208f5cp+5f;       // 36.07 (0x421047AE)
constexpr float kSupportReach = 0x1.64ccccp+3f;   // 11.15 (0x41326666)
constexpr float kAheadDistance = 0x1.24ccccp+3f;  // 9.15 (0x41126666)

constexpr uint32_t kLocalDirSin = 0, kLocalDirCos = 4;     // sin/cos of the action's direction
constexpr uint32_t kLocalGoalSin = 8, kLocalGoalCos = 16;  // sin/cos of the heading to the target
constexpr uint32_t kLocalAhead = 12;              // the target heading's sin times 9.15
constexpr uint32_t kLocalPostHeading = 20;

// |x| as the original computes it: negated when 0 > x (so -0 stays -0).
float magnitude(float x) { return 0.0f > x ? -x : x; }

float length_or_zero(float dx, float dz) {
    const float square = dx * dx + dz * dz;
    return kTinySquare > square ? 0.0f : std::sqrt(square);
}

}  // namespace

// player_action_support_point @0C0F3774: the point of a player the team's play byte hands to the action (play byte
// 2). Its x is the AI's per-level x (level 10, 9 or 8 as the spot is within 18.04, 26.92 or deeper along x) scaled
// by the team, plus, unless already beyond 36.07, part of the spot's depth beyond the band edge; its z comes from
// player_step_axis. A point within 11.15 of the spot is moved to as far from the spot as the point 11.15 along the
// action's direction. For a spot deeper than 26.92 the point is then, with team play byte 3, moved ahead with the
// heading to the target, and, when it lies inside the cone from the spot to the target's posts, pushed sideways
// by the cone's half width at the target. The result is the AI's direct and held point.
void action_support_point(uint32_t action, uint32_t player, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t actionTeam = ctx.team(load<uint8_t>(action + kActionTeam));
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);

    // The band of the spot's depth: 0 beyond 26.92, 1 beyond 18.035, else 2; depth = how far beyond, truncated.
    uint32_t band;
    int32_t depth;
    if (magnitude(load<float>(action + kActionSpotX)) > kDeepX) {
        band = 0;
        depth = static_cast<int32_t>(op_ftrc(magnitude(load<float>(action + kActionSpotX)) + -kDeepX));
    } else if (magnitude(load<float>(action + kActionSpotX)) > kMiddleX) {
        band = 1;
        depth = static_cast<int32_t>(op_ftrc(magnitude(load<float>(action + kActionSpotX)) + -kMiddleX));
    } else {
        band = 2;
        depth = 0;
    }
    const uint32_t level = static_cast<uint32_t>(kTopLevel) - band;
    if (depth >= kTopLevel) depth = kTopLevel;
    if (!(depth > 0)) depth = 0;
    int32_t extra = 0;
    const int8_t mode = load<int8_t>(team + kTeamSupportMode);
    if (mode == 0) {
        extra = static_cast<int32_t>(op_ftrc(static_cast<float>(depth) * kDepthShareA));
    } else if (mode == 1) {
        extra = static_cast<int32_t>(op_ftrc(static_cast<float>(depth) * kDepthShareB));
    }

    const uint32_t levelIndex = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(level)));
    float x = load<float>(team + kTeamSupportScale) * load<float>(ai + kAiLevelX + 4 * levelIndex);
    if (kNoExtraX > x) x = static_cast<float>(extra) * load<float>(team + kTeamSupportScale) + x;
    float z = call_game<float>(kStepAxis, ai, level);

    const float distance =
        length_or_zero(load<float>(action + kActionSpotX) - x, load<float>(action + kActionSpotZ) - z);
    if (kSupportReach > distance) {
        const math::SineCosine direction = math::fsca_sin_cos(load<uint16_t>(action + kActionDirection));
        store<float>(frame[kLocalDirSin], direction.sin);
        store<float>(frame[kLocalDirCos], direction.cos);
        const float reachX = kSupportReach * load<float>(frame[kLocalDirSin]) + load<float>(action + kActionSpotX);
        const float reachZ = kSupportReach * load<float>(frame[kLocalDirCos]) + load<float>(action + kActionSpotZ);
        const float push = length_or_zero(reachX - x, reachZ - z);
        x = push * load<float>(frame[kLocalDirSin]) + x;
        z = push * load<float>(frame[kLocalDirCos]) + z;
    }

    if (band == 0) {
        // The spot and the target are re-read after every call, as the original does.
        const auto spot_x = [action]() { return load<float>(action + kActionSpotX); };
        const auto spot_z = [action]() { return load<float>(action + kActionSpotZ); };
        const auto target_x = [actionTeam]() { return load<float>(actionTeam + kTeamTargetX); };
        const auto target_z = [actionTeam]() { return load<float>(actionTeam + kTeamTargetZ); };
        const float targetDistance = length_or_zero(spot_x() - target_x(), spot_z() - target_z());
        const uint32_t toTarget =
            static_cast<uint16_t>(context_angle(context, target_x() - spot_x(), target_z() - spot_z()));
        const math::SineCosine aim = math::fsca_sin_cos(toTarget);
        store<float>(frame[kLocalGoalSin], aim.sin);
        store<float>(frame[kLocalGoalCos], aim.cos);
        store<float>(frame[kLocalAhead], load<float>(frame[kLocalGoalSin]) * kAheadDistance);
        const uint32_t toFirstPost =
            static_cast<uint16_t>(context_angle(context, target_x() - spot_x(), -spot_z() + kHalfGoalWidth));
        store<uint32_t>(frame[kLocalPostHeading], toFirstPost);
        const uint32_t toSecondPost =
            static_cast<uint16_t>(context_angle(context, target_x() - spot_x(), -spot_z() + -kHalfGoalWidth));
        const int32_t opening = static_cast<int16_t>(toSecondPost - load<uint32_t>(frame[kLocalPostHeading]));
        // Half the opening (a non-negative 16-bit value, so the compiler's signed halving is a plain shift).
        const int32_t halfOpening = static_cast<int16_t>(
            static_cast<int32_t>(static_cast<uint16_t>(opening < 0 ? -opening : opening)) >> 1);
        // The tangent is computed twice, once for the sign test and once for the value, as the original does.
        float halfWidth;
        if (0.0f > call_game<float>(kTanU16, halfOpening) * targetDistance) {
            halfWidth = -(call_game<float>(kTanU16, halfOpening) * targetDistance);
        } else {
            halfWidth = call_game<float>(kTanU16, halfOpening) * targetDistance;
        }

        const uint32_t playByte = spot_x() + load<float>(frame[kLocalAhead]) > x ? kTeamPlayA : kTeamPlayB;
        if (load<int8_t>(team + playByte) == kTeamPlayAhead) x = spot_x() + load<float>(frame[kLocalAhead]);
        const int32_t inside = call_game<int32_t>(kInViewBand, toTarget, x, z, spot_x(), spot_z(), 0.0f,
                                                  targetDistance, halfWidth * 2.0f);
        if (inside == 1) {
            const uint32_t toPoint = static_cast<uint16_t>(context_angle(context, x - spot_x(), z - spot_z()));
            const int32_t side = static_cast<int16_t>(
                toPoint - static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(action + kActionDirection))));
            const float lean = load<float>(team + (side >= 0 ? kTeamPostLeanA : kTeamPostLeanB));
            z = halfWidth * lean + z;
        }
    }

    store<float>(ai + kDirectX, x);
    store<float>(ai + kDirectZ, z);
    store<float>(ai + kHeldX, load<float>(ai + kDirectX));
    store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F32A8, player_action_assign_points, game::player::action_assign_points)
VS2_GAME_FUNCTION(0x0C0F3774, player_action_support_point, game::player::action_support_point)
