// State steps of the camera-following player records (the ones the state dispatcher runs through its handler table):
// each sets the position target - from the record's own offsets, the followed player or the world object - then the
// camera follows, the player steps toward the target and the movement update or the follow step finishes.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearFlags = 0x0C076FE4;         // player_clear_flags(record)
constexpr uint32_t kEaseMotion = 0x0C079CB4;         // player_ease_motion_offsets(player)
constexpr uint32_t kSetPosition = 0x0C079B6A;        // player_set_position(player, x, y, z)
constexpr uint32_t kSmoothFollow = 0x0C079968;       // camera_smooth_follow(player, rate)
constexpr uint32_t kStepTowardTarget = 0x0C079E64;   // player_step_toward_target_limited(player, limit)
constexpr uint32_t kUpdateMovement = 0x0C079F2C;     // player_update_movement(player)
constexpr uint32_t kFollowTargetStep = 0x0C0789A0;   // player_follow_target_step(player, limit)
constexpr uint32_t kFollowStateStep = 0x0C0789CC;    // player_follow_state_step(player, value, time, b95, b102)
constexpr uint32_t kViewMatrix = 0x0C114238;         // gfx_get_view_matrix() -> matrix
constexpr uint32_t kCameraFocal = 0x0C1147B6;        // camera_get_focal() -> focal length
constexpr uint32_t kProjectMarker = 0x0C0932F2;      // hud_project_point_marker(record, kind, matrix, 6 floats)

// Match context words.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxMarkers = 36, kCtxFlagsRecord = 28, kCtxClockRecord = 52;
constexpr uint32_t kWorldObject = 14488;           // world: pointer to an object (x +8, height +12, z +16)
constexpr uint32_t kObjectX = 8, kObjectHeight = 12, kObjectZ = 16;
constexpr uint32_t kClockPhase = 16, kClockElapsed = 32;
constexpr uint32_t kStateFollowedMode = 112, kStateFollowedAlt = 116, kStateFollowed = 128;  // match state
constexpr uint32_t kStateFocus = 124, kStateFocusBias = 136, kStateLooked = 176;
constexpr uint32_t kStateViewSource = 60;          // match state: player number

// Followed player.
constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;

// The camera-following record.
constexpr uint32_t kTargetX = 0, kTargetY = 4, kTargetZ = 8;  // floats written by some steps
constexpr uint32_t kOwnX = 36, kOwnY = 40, kOwnZ = 44;         // its own position target
constexpr uint32_t kHoldActive = 92;     // u8
constexpr uint32_t kHoldTime = 100;      // s16
constexpr uint32_t kRateBoost = 102;     // s8: non-zero scales the follow limit by +104
constexpr uint32_t kRateScale = 104;     // float
constexpr uint32_t kOffsetX = 144, kOffsetY = 148, kOffsetZ = 152;  // floats added to the target
constexpr uint32_t kState = 176;         // s8

// Control record (match context +24).
constexpr uint32_t kControlFollowedRef = 0;   // pointer to a record whose word +792 is a player number
constexpr uint32_t kFollowedNumber = 792;
constexpr uint32_t kControlTeam = 8;          // u8: team index
constexpr uint32_t kControlSide = 32;         // float: its sign picks the side
constexpr uint32_t kControlHeading = 60;      // u16: a binary angle
constexpr uint32_t kTeamFacing = 48;          // s8 of the team record

constexpr float kHalf = 0.5f;
constexpr float kSmallStep = 0.01f;                 // 0x3C23D70A
constexpr float kTinyStep = 1e-06f;                 // 0x358637BD
constexpr float kLiftedHeight = 1.3f;               // 0x3FA66666
constexpr float kLowHeight = 0x1.999998p-2f;        // 0.4 (0x3ECCCCCC)
constexpr float kBaseRate = 0.08f;                  // 0x3DA3D70A
constexpr float kRateStep = 0x1.0624dcp-8f;         // 0.004 (0x3B83126E)
constexpr float kPlainRate = 0.16f;                 // 0x3E23D70A

uint32_t world_object(ContextPointer context) {
    return load<uint32_t>(context_word(context, kCtxWorld) + kWorldObject);
}

}  // namespace

// player_clamp_pos_58_24 @0C078904: the look target `out` (x, y, z) of clock phase 17: the x of the match state's
// player +176, height 5 and z 10 toward the side of its z (-10 when it is not positive). In phase 14 the original
// then also tests for phase 16 (kept as written; both cannot hold) before setting x to +-58.24 by the side of the
// world's ball x.
void phase17_look_target(uint32_t out, ContextPointer context) {
    const GuestFrame frame(4);  // one local: the clock record
    const MatchContext ctx(context);
    const uint32_t clock = context_word(context, kCtxClockRecord);
    store<uint32_t>(frame[0], clock);
    const int32_t phase = load<int16_t>(clock + kClockPhase);
    if (phase != 17) {
        if (phase != 14) return;
        if (phase != 16) return;
        constexpr uint32_t kWorldBall = 14488;     // pointer: the ball object (x +8)
        constexpr float kGoalX = 0x1.d1eb84p+5f;   // 58.24 (0x4268F5C2)
        const uint32_t ball = load<uint32_t>(context_word(context, 4) + kWorldBall);
        store<float>(out, load<float>(ball + 8) > 0.0f ? kGoalX : -kGoalX);
        return;
    }
    const uint32_t player = ctx.player(load<int32_t>(ctx.state() + kStateLooked));
    store<float>(out + 0, load<float>(player + kPlayerX));
    store<float>(out + 4, 5.0f);
    store<float>(out + 8, load<float>(player + kPlayerZ) > 0.0f ? 10.0f : -10.0f);
}

// player_ease_and_step_position @0C077646: clears the flags of the context's record +28 and +102, then by the clock's
// elapsed frames: past 670 the record follows player 0 (target 22, 10, z - 0.06); past 510 it moves to (-1, 1.7,
// -13.3) and past 360 to (1, 1.7, -13.3) (target +-1, 0.8, -11); else to (0, its y + 0.012 or 0.3 past 350, -12),
// target (0, 0.3, z + 0.033).
void ease_and_step_position(uint32_t self, ContextPointer context) {
    constexpr float kLift = 0x1.333332p-2f;                        // 0.3 (0x3E999999)
    constexpr float kEarlyHeight = 0x1.b33332p+0f;                   // 1.7 (0x3FD99999)
    constexpr float kEarlyZ = -0x1.a99998p+3f;                       // -13.3 (0xC154CCCC)
    constexpr float kEarlyTargetY = 0x1.999998p-1f;                  // 0.8 (0x3F4CCCCC)
    // r12, r13, fr12..fr15 and pr.
    const GuestFrame frame(28);
    const MatchContext ctx(context);
    const uint32_t leader = ctx.player(0);
    call_game(kClearFlags, context_word(context, kCtxFlagsRecord));
    store<uint8_t>(self + kRateBoost, 0);
    if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 670) {
        const float z = load<float>(self + kTargetZ) - 0.06f;
        call_game(kEaseMotion, self, context);
        call_game(kSetPosition, self, load<float>(leader + kPlayerX), load<float>(leader + kPlayerY),
                  load<float>(leader + kPlayerZ), context);
        call_game(kStepTowardTarget, self, 1.0f);
        store<float>(self + kTargetX, 22.0f);
        store<float>(self + kTargetY, 10.0f);
        store<float>(self + kTargetZ, z);
        return;
    }
    constexpr float kLimit = 5.0f;
    if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 510) {
        call_game(kSetPosition, self, -1.0f, kEarlyHeight, kEarlyZ, context);
        call_game(kStepTowardTarget, self, kLimit);
        store<float>(self + kTargetX, 1.0f);
    } else if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 360) {
        call_game(kSetPosition, self, 1.0f, kEarlyHeight, kEarlyZ, context);
        call_game(kStepTowardTarget, self, kLimit);
        store<float>(self + kTargetX, -1.0f);
    } else {
        const float z = load<float>(self + kTargetZ) + 0.033f;
        float y = load<float>(self + kOwnY) + 0x1.89374ap-7f;  // 0.012 (0x3C449BA5)
        if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 350) y = kLift;
        call_game(kSetPosition, self, 0.0f, y, -12.0f, context);
        call_game(kStepTowardTarget, self, kLimit);
        store<float>(self + kTargetX, 0.0f);
        store<float>(self + kTargetY, kLift);
        store<float>(self + kTargetZ, z);
        return;
    }
    store<float>(self + kTargetY, kEarlyTargetY);
    store<float>(self + kTargetZ, -11.0f);
}

// player_ease_motion_set_position @0C0785C8: eases the motion offsets and sets the position on the world object (x,
// 0.5 + a tenth of its height above 1 - six tenths of that beyond z 31 -, z) plus the record's offsets; the follow
// step's limit is 0.5 in clock phase 3, else 0.16 - 0.004 * +104 with the rate boost or 0.08, scaled by
// -z * 0.0882 when the record's z is not above -26 and the object is higher than 1, else by -z * 0.0588 when z is
// not positive.
void ease_motion_set_position(uint32_t self, ContextPointer context) {
    constexpr float kHeightScale = 0x1.999998p-4f;   // 0.1 (0x3DCCCCCC)
    constexpr float kFarScale = 0x1.333332p-1f;      // 0.6 (0x3F199999)
    constexpr float kHighSlope = 0x1.696968p-4f;     // 0.0882 (0x3DB4B4B4)
    constexpr float kLowSlope = 0x1.e1e1e0p-5f;      // 0.0588 (0x3D70F0F0)
    // r13, fr14, fr15, pr and 12 bytes of locals (the world record, the object, the world record again).
    float limit;
    {
        const GuestFrame frame(28);
        call_game(kEaseMotion, self, context);
        float lift = 0.0f;
        if (load<float>(world_object(context) + kObjectHeight) + -1.0f > 0.0f) {
            const uint32_t world = context_word(context, kCtxWorld);
            store<uint32_t>(frame[4], world);
            const uint32_t object = load<uint32_t>(world + kWorldObject);
            lift = load<float>(object + kObjectHeight);
            const float z = load<float>(object + kObjectZ);
            lift = lift * kHeightScale;
            if (z > 31.0f) lift = lift * kFarScale;
        }
        const uint32_t world = context_word(context, kCtxWorld);
        store<uint32_t>(frame[0], world);
        const uint32_t object = load<uint32_t>(world + kWorldObject);
        store<uint32_t>(frame[8], object);
        const float z = load<float>(object + kObjectZ) + load<float>(self + kOffsetZ);
        lift = lift + load<float>(self + kOffsetY);
        const float x = load<float>(object + kObjectX) + load<float>(self + kOffsetX);
        call_game(kSetPosition, self, x, lift + kHalf, z, context);

        if (load<int16_t>(context_word(context, kCtxClockRecord) + kClockPhase) == 3)
            limit = kHalf;
        else if (load<int8_t>(self + kRateBoost) != 0)
            limit = -(load<float>(self + kRateScale) * kRateStep) + kPlainRate;
        else
            limit = kBaseRate;
        if (!(load<float>(self + kOwnZ) > -26.0f) && load<float>(world_object(context) + kObjectHeight) > 1.0f)
            limit = limit * -(load<float>(self + kOwnZ) * kHighSlope);
        else if (!(load<float>(self + kOwnZ) > 0.0f))
            limit = limit * -(load<float>(self + kOwnZ) * kLowSlope);
    }
    tail_call_game(kFollowTargetStep, self, limit);
}

// player_ease_motion_then_follow @0C07848C: eases the motion offsets and sets the position on the match state's
// player +60 (x, 0.5, z) plus the record's offsets; the follow step's limit is 0.08 + 0.004 * +104 with the rate
// boost, else 0.16, scaled by -z * 0.0441 when the record's z is not above -17.
void ease_motion_then_follow(uint32_t self, ContextPointer context) {
    constexpr float kSlope = 0x1.696968p-5f;  // 0.0441 (0x3D34B4B4)
    float limit;
    {
        const GuestFrame frame(12);  // r12, r13 and pr
        const MatchContext ctx(context);
        const uint32_t source = ctx.player(load<int32_t>(ctx.state() + kStateViewSource));
        call_game(kEaseMotion, self, context);
        const float z = load<float>(source + kPlayerZ) + load<float>(self + kOffsetZ);
        const float y = load<float>(self + kOffsetY) + kHalf;
        const float x = load<float>(source + kPlayerX) + load<float>(self + kOffsetX);
        call_game(kSetPosition, self, x, y, z, context);
        if (load<int8_t>(self + kRateBoost) != 0)
            limit = kRateStep * load<float>(self + kRateScale) + kBaseRate;
        else
            limit = kPlainRate;
        if (!(load<float>(self + kOwnZ) > -17.0f)) limit = limit * -(load<float>(self + kOwnZ) * kSlope);
    }
    tail_call_game(kFollowTargetStep, self, limit);
}

// player_follow_camera_update @0C077F7A: moves to its own target, follows, steps and updates the movement; then a
// running hold (+92 = 1) counts +100 down and, once below zero, ends with state 3; without a hold +100 is cleared.
void follow_camera_update(uint32_t self, ContextPointer context) {
    const GuestFrame frame(8);  // r13 and pr
    call_game(kSetPosition, self, load<float>(self + kOwnX), load<float>(self + kOwnY), load<float>(self + kOwnZ),
              context);
    call_game(kSmoothFollow, self, kHalf, context);
    call_game(kStepTowardTarget, self, kSmallStep);
    call_game(kUpdateMovement, self, context);
    if (load<uint8_t>(self + kHoldActive) == 1) {
        const int16_t time = static_cast<int16_t>(load<int16_t>(self + kHoldTime) - 1);
        store<int16_t>(self + kHoldTime, time);
        if (time >= 0) return;
        store<int8_t>(self + kState, 3);
        store<uint8_t>(self + kHoldActive, 0);
    } else {
        store<int16_t>(self + kHoldTime, 0);
    }
}

// player_follow_view_matrix_tail @0C0783CA: moves to its own target, follows, steps and updates the movement, then
// projects the world object's point (x, z) as marker kind 7 of the context's marker record +36 (scale 2, alpha 255).
void follow_view_matrix_tail(uint32_t self, ContextPointer context) {
    uint32_t matrix;
    float focal, x, z;
    {
        // r13, pr and two locals: the world record and its object.
        const GuestFrame frame(16);
        call_game(kSetPosition, self, load<float>(self + kOwnX), load<float>(self + kOwnY), load<float>(self + kOwnZ),
                  context);
        call_game(kSmoothFollow, self, kHalf, context);
        call_game(kStepTowardTarget, self, kSmallStep);
        call_game(kUpdateMovement, self, context);
        const uint32_t world = context_word(context, kCtxWorld);
        store<uint32_t>(frame[0], world);
        const uint32_t object = load<uint32_t>(world + kWorldObject);
        store<uint32_t>(frame[4], object);
        // The two coordinates and the matrix are pushed around the calls and popped as the arguments.
        const PushedWords point({load<uint32_t>(object + kObjectZ), load<uint32_t>(load<uint32_t>(frame[4]) + kObjectX)});
        {
            const uint32_t viewMatrix = call_game<uint32_t>(kViewMatrix, context);
            const PushedWords pushedMatrix({viewMatrix});
            focal = call_game<float>(kCameraFocal, context);
            matrix = load<uint32_t>(pushedMatrix[0]);
        }
        x = load<float>(point[0]);
        z = load<float>(point[4]);
    }
    constexpr float kScale = 2.0f;  // fldi1 + fadd
    tail_call_game(kProjectMarker, context_word(context, kCtxMarkers), 7, matrix, kScale, focal, x, 0.0f, z, 255.0f,
                   context);
}

// player_set_position_follow_tail @0C078514: marks the hold active and sets the position on the match state's
// followed player (+128, or the byte +116 in follow mode 3) at height 0.4, or on its focus player (+124) at height
// 1.3 when the focus bias +136 is positive; then the follow step with the tiny limit.
void set_position_follow_tail(uint32_t self, ContextPointer context) {
    {
        const GuestFrame frame(12);  // r12, r13 and pr
        const MatchContext ctx(context);
        uint32_t followed = ctx.player(load<int32_t>(ctx.state() + kStateFollowed));
        if (load<int32_t>(ctx.state() + kStateFollowedMode) == 3)
            followed = ctx.player(load<int8_t>(ctx.state() + kStateFollowedAlt));
        store<uint8_t>(self + kHoldActive, 1);
        float y;
        if (load<int8_t>(ctx.state() + kStateFocusBias) >= 1) {
            followed = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
            y = kLiftedHeight;
        } else {
            y = kLowHeight;
        }
        const float z = load<float>(followed + kPlayerZ);
        call_game(kSetPosition, self, load<float>(followed + kPlayerX), y, z, context);
    }
    tail_call_game(kFollowTargetStep, self, kTinyStep);
}

// player_set_state_from_byte_92 @0C078022: the follow state step with value 11.5 while the hold runs (+92 = 1), else
// 7, and 15 when +100 is 1; hold time 30, byte +95 -2 and byte +102 3.
void follow_state_from_hold(uint32_t self) {
    float value = load<uint8_t>(self + kHoldActive) == 1 ? 11.5f : 7.0f;
    if (load<int16_t>(self + kHoldTime) == 1) value = 15.0f;
    tail_call_game(kFollowStateStep, self, value, 30, -2, 3);
}

// player_set_state_from_word_100 @0C0780B2: the follow state step with value 15 when +100 is 1, else 7; hold time 80,
// byte +95 -2 and byte +102 0.
void follow_state_from_time(uint32_t self) {
    const float value = load<int16_t>(self + kHoldTime) == 1 ? 15.0f : 7.0f;
    tail_call_game(kFollowStateStep, self, value, 80, -2, 0);
}

// player_smooth_follow_step_tail @0C0777FA: moves to its own target, follows, steps and updates the movement.
void smooth_follow_step(uint32_t self, ContextPointer context) {
    {
        const GuestFrame frame(8);  // r13 and pr
        call_game(kSetPosition, self, load<float>(self + kOwnX), load<float>(self + kOwnY), load<float>(self + kOwnZ),
                  context);
        call_game(kSmoothFollow, self, kHalf, context);
        call_game(kStepTowardTarget, self, kSmallStep);
    }
    tail_call_game(kUpdateMovement, self, context);
}

// player_state_6_tail_step @0C0780E6: the follow state step on the control's side (time 35, byte +95 -2 when its
// float +32 is not positive, else 40 and 2; byte +102 3) with value 15 for a hold of 1 on that side, else 7 plus
// 0.00109 per unit of the heading gap between the control's u16 +60 and the team's facing (+-5632 or +-27136 by the
// team byte +48 and the side) when the gap's sign agrees with the sign of the followed player's x * z.
void state6_follow_step(uint32_t self, ContextPointer context) {
    constexpr float kGapScale = 0x1.1dbca8p-10f;  // 0.00109 (0x3A8EDE54)
    float value;
    uint32_t time, byte95;
    {
        const GuestFrame frame(16);  // r12, r13, fr15 and one local
        const MatchContext ctx(context);
        const uint32_t control = context_word(context, kCtxControlRecord);
        const uint32_t team = ctx.team(load<uint8_t>(control + kControlTeam));
        const uint32_t followed =
            ctx.player(load<int32_t>(load<uint32_t>(control + kControlFollowedRef) + kFollowedNumber));
        const uint8_t negativeSide = load<float>(control + kControlSide) > 0.0f ? 0 : 1;
        store<uint8_t>(frame[0], negativeSide);
        if (negativeSide == 1) {
            time = 35;
            byte95 = static_cast<uint32_t>(-2);
        } else {
            byte95 = 2;
            time = 40;
        }
        if (load<int16_t>(self + kHoldTime) == 1 && negativeSide == 1) {
            value = 15.0f;
        } else {
            const uint32_t heading = load<uint16_t>(context_word(context, kCtxControlRecord) + kControlHeading);
            store<uint32_t>(frame[0], heading);
            int32_t facing;
            if (load<int8_t>(team + kTeamFacing) == 0)
                facing = negativeSide == 1 ? -5632 : -27136;
            else
                facing = negativeSide == 1 ? 5632 : 27136;
            const int16_t gap = static_cast<int16_t>(load<uint32_t>(frame[0]) - static_cast<uint32_t>(facing));
            const float product = load<float>(followed + kPlayerX) * load<float>(followed + kPlayerZ);
            float extra;
            if ((0.0f > product && gap < 0) || (product > 0.0f && gap >= 0)) {
                const int32_t magnitude = gap >= 0 ? gap : -gap;
                extra = static_cast<float>(static_cast<int32_t>(magnitude & 0xFFFF)) * kGapScale;
            } else {
                extra = 0.0f;
            }
            value = extra + 7.0f;
        }
    }
    tail_call_game(kFollowStateStep, self, value, time, byte95, 3, context);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078904, player_clamp_pos_58_24, game::player::phase17_look_target)
VS2_GAME_FUNCTION(0x0C077646, player_ease_and_step_position, game::player::ease_and_step_position)
VS2_GAME_FUNCTION(0x0C0785C8, player_ease_motion_set_position, game::player::ease_motion_set_position)
VS2_GAME_FUNCTION(0x0C07848C, player_ease_motion_then_follow, game::player::ease_motion_then_follow)
VS2_GAME_FUNCTION(0x0C077F7A, player_follow_camera_update, game::player::follow_camera_update)
VS2_GAME_FUNCTION(0x0C0783CA, player_follow_view_matrix_tail, game::player::follow_view_matrix_tail)
VS2_GAME_FUNCTION(0x0C078514, player_set_position_follow_tail, game::player::set_position_follow_tail)
VS2_GAME_FUNCTION(0x0C078022, player_set_state_from_byte_92, game::player::follow_state_from_hold)
VS2_GAME_FUNCTION(0x0C0780B2, player_set_state_from_word_100, game::player::follow_state_from_time)
VS2_GAME_FUNCTION(0x0C0777FA, player_smooth_follow_step_tail, game::player::smooth_follow_step)
VS2_GAME_FUNCTION(0x0C0780E6, player_state_6_tail_step, game::player::state6_follow_step)
