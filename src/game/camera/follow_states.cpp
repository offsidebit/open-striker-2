// State steps of the camera while it follows a player or the ball (the ones the state dispatcher runs through its
// handler table): each sets the aim target - from the record's own offsets, the followed player or the world object -
// then the camera steps toward it and the eye update or the follow step finishes.
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "camera/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::camera {

using player::MatchContext;
using player::context_word;
using player::kCtxControlRecord;
namespace {

// Match context words.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxMarkers = 36, kCtxClockRecord = 52;

constexpr uint32_t kWorldObject = 14488;           // world: pointer to an object (x +8, height +12, z +16)
constexpr uint32_t kObjectX = 8, kObjectHeight = 12, kObjectZ = 16;
constexpr uint32_t kClockPhase = 16, kClockElapsed = 32;
constexpr uint32_t kStateFollowedMode = 112, kStateFollowedAlt = 116, kStateFollowed = 128;  // match state
constexpr uint32_t kStateFocus = 124, kStateFocusBias = 136, kStateLooked = 176;
constexpr uint32_t kStateViewSource = 60;          // match state: player number

// Followed player.
constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;

// The camera-following record.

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

// camera_phase_17_eye @0C078904: the look target `out` (x, y, z) of clock phase 17: the x of the match state's
// player +176, height 5 and z 10 toward the side of its z (-10 when it is not positive). In phase 14 the original
// then also tests for phase 16 (kept as written; both cannot hold) before setting x to +-58.24 by the side of the
// world's ball x.
void phase_17_eye(camera::CameraRecord& cam, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t clock = context_word(context, kCtxClockRecord);
    const int32_t phase = load<int16_t>(clock + kClockPhase);
    if (phase != 17) {
        if (phase != 14) return;
        if (phase != 16) return;
        constexpr uint32_t kWorldBall = 14488;     // pointer: the ball object (x +8)
        constexpr float kGoalX = 0x1.d1eb84p+5f;   // 58.24 (0x4268F5C2)
        const uint32_t ball = load<uint32_t>(context_word(context, 4) + kWorldBall);
        cam.eye.x = load<float>(ball + 8) > 0.0f ? kGoalX : -kGoalX;
        return;
    }
    const uint32_t player = ctx.player(load<int32_t>(ctx.state() + kStateLooked));
    cam.eye.x = load<float>(player + kPlayerX);
    cam.eye.y = 5.0f;
    cam.eye.z = load<float>(player + kPlayerZ) > 0.0f ? 10.0f : -10.0f;
}

// camera_timed_track_step @0C077646: clears the match camera's follow flags and its blend mode (+102), then by the
// clock's elapsed frames: past 670 it aims at player 0 (eye at 22, 10, z - 0.06); past 510 it aims at (-1, 1.7,
// -13.3) with the eye at (1, 0.8, -11) and past 360 at (1, 1.7, -13.3) with the eye at (-1, 0.8, -11); else it aims at
// (0, its y + 0.012 or 0.3 past 350, -12) with the eye at (0, 0.3, z + 0.033).
void timed_track_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr float kLift = 0x1.333332p-2f;                        // 0.3 (0x3E999999)
    constexpr float kEarlyHeight = 0x1.b33332p+0f;                   // 1.7 (0x3FD99999)
    constexpr float kEarlyZ = -0x1.a99998p+3f;                       // -13.3 (0xC154CCCC)
    constexpr float kEarlyTargetY = 0x1.999998p-1f;                  // 0.8 (0x3F4CCCCC)
    const MatchContext ctx(context);
    const uint32_t leader = ctx.player(0);
    call::camera_clear_follow_flags(camera::match_camera(context));
    cam.blendMode = 0;
    if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 670) {
        const float z = cam.eye.z - 0.06f;
        call::camera_ease_aim_offsets(cam);
        call::camera_set_aim_target(cam, load<float>(leader + kPlayerX), load<float>(leader + kPlayerY),
                  load<float>(leader + kPlayerZ));
        call::camera_step_aim(cam, 1.0f);
        cam.eye.x = 22.0f;
        cam.eye.y = 10.0f;
        cam.eye.z = z;
        return;
    }
    constexpr float kLimit = 5.0f;
    if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 510) {
        call::camera_set_aim_target(cam, -1.0f, kEarlyHeight, kEarlyZ);
        call::camera_step_aim(cam, kLimit);
        cam.eye.x = 1.0f;
    } else if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 360) {
        call::camera_set_aim_target(cam, 1.0f, kEarlyHeight, kEarlyZ);
        call::camera_step_aim(cam, kLimit);
        cam.eye.x = -1.0f;
    } else {
        const float z = cam.eye.z + 0.033f;
        float y = cam.lookAtTarget.y + 0x1.89374ap-7f;  // 0.012 (0x3C449BA5)
        if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) > 350) y = kLift;
        call::camera_set_aim_target(cam, 0.0f, y, -12.0f);
        call::camera_step_aim(cam, kLimit);
        cam.eye.x = 0.0f;
        cam.eye.y = kLift;
        cam.eye.z = z;
        return;
    }
    cam.eye.y = kEarlyTargetY;
    cam.eye.z = -11.0f;
}

// camera_follow_ball_step @0C0785C8: eases the motion offsets and sets the position on the world object (x,
// 0.5 + a tenth of its height above 1 - six tenths of that beyond z 31 -, z) plus the record's offsets; the follow
// step's limit is 0.5 in clock phase 3, else 0.16 - 0.004 * +104 with the rate boost or 0.08, scaled by
// -z * 0.0882 when the record's z is not above -26 and the object is higher than 1, else by -z * 0.0588 when z is
// not positive.
void follow_ball_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr float kHeightScale = 0x1.999998p-4f;   // 0.1 (0x3DCCCCCC)
    constexpr float kFarScale = 0x1.333332p-1f;      // 0.6 (0x3F199999)
    constexpr float kHighSlope = 0x1.696968p-4f;     // 0.0882 (0x3DB4B4B4)
    constexpr float kLowSlope = 0x1.e1e1e0p-5f;      // 0.0588 (0x3D70F0F0)
    // r13, fr14, fr15, pr and 12 bytes of locals (the world record, the object, the world record again).
    float limit;
    {
        call::camera_ease_aim_offsets(cam);
        float lift = 0.0f;
        if (load<float>(world_object(context) + kObjectHeight) + -1.0f > 0.0f) {
            const uint32_t world = context_word(context, kCtxWorld);
            const uint32_t object = load<uint32_t>(world + kWorldObject);
            lift = load<float>(object + kObjectHeight);
            const float z = load<float>(object + kObjectZ);
            lift = lift * kHeightScale;
            if (z > 31.0f) lift = lift * kFarScale;
        }
        const uint32_t world = context_word(context, kCtxWorld);
        const uint32_t object = load<uint32_t>(world + kWorldObject);
        const float z = load<float>(object + kObjectZ) + cam.offset.z;
        lift = lift + cam.offset.y;
        const float x = load<float>(object + kObjectX) + cam.offset.x;
        call::camera_set_aim_target(cam, x, lift + kHalf, z);

        if (load<int16_t>(context_word(context, kCtxClockRecord) + kClockPhase) == 3)
            limit = kHalf;
        else if (cam.blendMode != 0)
            limit = -(cam.blendStep * kRateStep) + kPlainRate;
        else
            limit = kBaseRate;
        if (!(cam.lookAtTarget.z > -26.0f) && load<float>(world_object(context) + kObjectHeight) > 1.0f)
            limit = limit * -(cam.lookAtTarget.z * kHighSlope);
        else if (!(cam.lookAtTarget.z > 0.0f))
            limit = limit * -(cam.lookAtTarget.z * kLowSlope);
    }
    call::camera_follow_aim_target.tail(cam, limit);
}

// camera_follow_view_player_step @0C07848C: eases the motion offsets and sets the position on the match state's
// player +60 (x, 0.5, z) plus the record's offsets; the follow step's limit is 0.08 + 0.004 * +104 with the rate
// boost, else 0.16, scaled by -z * 0.0441 when the record's z is not above -17.
void follow_view_player_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr float kSlope = 0x1.696968p-5f;  // 0.0441 (0x3D34B4B4)
    float limit;
    {
        const MatchContext ctx(context);
        const uint32_t source = ctx.player(load<int32_t>(ctx.state() + kStateViewSource));
        call::camera_ease_aim_offsets(cam);
        const float z = load<float>(source + kPlayerZ) + cam.offset.z;
        const float y = cam.offset.y + kHalf;
        const float x = load<float>(source + kPlayerX) + cam.offset.x;
        call::camera_set_aim_target(cam, x, y, z);
        if (cam.blendMode != 0)
            limit = kRateStep * cam.blendStep + kBaseRate;
        else
            limit = kPlainRate;
        if (!(cam.lookAtTarget.z > -17.0f)) limit = limit * -(cam.lookAtTarget.z * kSlope);
    }
    call::camera_follow_aim_target.tail(cam, limit);
}

// camera_free_follow_hold_step @0C077F7A: moves to its own target, follows, steps and updates the movement; then a
// running hold (+92 = 1) counts +100 down and, once below zero, ends with state 3; without a hold +100 is cleared.
void free_follow_hold_step(camera::CameraRecord& cam) {
    call::camera_set_aim_target(cam, cam.lookAtTarget.x, cam.lookAtTarget.y, cam.lookAtTarget.z);
    call::camera_smooth_follow(cam, kHalf);
    call::camera_step_aim(cam, kSmallStep);
    call::camera_update_eye(cam);
    if (cam.holding == 1) {
        const int16_t time = static_cast<int16_t>(cam.holdTime - 1);
        cam.holdTime = time;
        if (time >= 0) return;
        cam.state = 3;
        cam.holding = 0;
    } else {
        cam.holdTime = 0;
    }
}

// camera_ball_marker_view_step @0C0783CA: moves to its own target, follows, steps and updates the movement, then
// projects the world object's point (x, z) as marker kind 7 of the context's marker record +36 (scale 2, alpha 255).
void ball_marker_view_step(camera::CameraRecord& cam, ContextPointer context) {
    uint32_t matrix;
    float focal, x, z;
    {
        call::camera_set_aim_target(cam, cam.lookAtTarget.x, cam.lookAtTarget.y, cam.lookAtTarget.z);
        call::camera_smooth_follow(cam, kHalf);
        call::camera_step_aim(cam, kSmallStep);
        call::camera_update_eye(cam);
        const uint32_t world = context_word(context, kCtxWorld);
        const uint32_t object = load<uint32_t>(world + kWorldObject);
        z = load<float>(object + kObjectZ);
        x = load<float>(object + kObjectX);
        matrix = call::gfx_get_view_matrix();
        focal = call::camera_get_focal();
    }
    constexpr float kScale = 2.0f;  // fldi1 + fadd
    call::hud_project_point_marker.tail(context_word(context, kCtxMarkers), 7, matrix, kScale, focal, x, 0.0f, z,
                                        255.0f);
}

// camera_hold_on_player_step @0C078514: marks the hold active and sets the position on the match state's
// followed player (+128, or the byte +116 in follow mode 3) at height 0.4, or on its focus player (+124) at height
// 1.3 when the focus bias +136 is positive; then the follow step with the tiny limit.
void hold_on_player_step(camera::CameraRecord& cam, ContextPointer context) {
    {
        const MatchContext ctx(context);
        uint32_t followed = ctx.player(load<int32_t>(ctx.state() + kStateFollowed));
        if (load<int32_t>(ctx.state() + kStateFollowedMode) == 3)
            followed = ctx.player(load<int8_t>(ctx.state() + kStateFollowedAlt));
        cam.holding = 1;
        float y;
        if (load<int8_t>(ctx.state() + kStateFocusBias) >= 1) {
            followed = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
            y = kLiftedHeight;
        } else {
            y = kLowHeight;
        }
        const float z = load<float>(followed + kPlayerZ);
        call::camera_set_aim_target(cam, load<float>(followed + kPlayerX), y, z);
    }
    call::camera_follow_aim_target.tail(cam, kTinyStep);
}

// camera_follow_player_short_hold_step @0C078022: the follow state step with value 11.5 while the hold runs (+92 = 1),
// else 7, and 15 when +100 is 1; hold time 30, byte +95 -2 and byte +102 3.
void follow_player_short_hold_step(camera::CameraRecord& cam) {
    float value = cam.holding == 1 ? 11.5f : 7.0f;
    if (cam.holdTime == 1) value = 15.0f;
    call::camera_follow_player_step.tail(cam, value, 30, -2, 3);
}

// camera_follow_player_long_hold_step @0C0780B2: the follow state step with value 15 when +100 is 1, else 7; hold time
// 80, byte +95 -2 and byte +102 0.
void follow_player_long_hold_step(camera::CameraRecord& cam) {
    const float value = cam.holdTime == 1 ? 15.0f : 7.0f;
    call::camera_follow_player_step.tail(cam, value, 80, -2, 0);
}

// camera_free_follow_step @0C0777FA: moves to its own target, follows, steps and updates the movement.
void free_follow_step(camera::CameraRecord& cam) {
    call::camera_set_aim_target(cam, cam.lookAtTarget.x, cam.lookAtTarget.y,
                              cam.lookAtTarget.z);
    call::camera_smooth_follow(cam, kHalf);
    call::camera_step_aim(cam, kSmallStep);
    call::camera_update_eye.tail(cam);
}

// camera_follow_player_heading_gap_step @0C0780E6: the follow state step on the control's side (time 35, byte +95 -2
// when its float +32 is not positive, else 40 and 2; byte +102 3) with value 15 for a hold of 1 on that side, else 7
// plus 0.00109 per unit of the heading gap between the control's u16 +60 and the team's facing (+-5632 or +-27136 by
// the team byte +48 and the side) when the gap's sign agrees with the sign of the followed player's x * z.
void follow_player_heading_gap_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr float kGapScale = 0x1.1dbca8p-10f;  // 0.00109 (0x3A8EDE54)
    float value;
    uint32_t time, byte95;
    {
        const MatchContext ctx(context);
        const uint32_t control = context_word(context, kCtxControlRecord);
        const uint32_t team = ctx.team(load<uint8_t>(control + kControlTeam));
        const uint32_t followed =
            ctx.player(load<int32_t>(load<uint32_t>(control + kControlFollowedRef) + kFollowedNumber));
        const uint8_t negativeSide = load<float>(control + kControlSide) > 0.0f ? 0 : 1;
        if (negativeSide == 1) {
            time = 35;
            byte95 = static_cast<uint32_t>(-2);
        } else {
            byte95 = 2;
            time = 40;
        }
        if (cam.holdTime == 1 && negativeSide == 1) {
            value = 15.0f;
        } else {
            const uint32_t heading = load<uint16_t>(context_word(context, kCtxControlRecord) + kControlHeading);
            int32_t facing;
            if (load<int8_t>(team + kTeamFacing) == 0)
                facing = negativeSide == 1 ? -5632 : -27136;
            else
                facing = negativeSide == 1 ? 5632 : 27136;
            const int16_t gap = static_cast<int16_t>(heading - static_cast<uint32_t>(facing));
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
    call::camera_follow_player_step.tail(cam, value, time, byte95, 3);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C078904, camera_phase_17_eye, game::camera::phase_17_eye)
VS2_GAME_FUNCTION(0x0C077646, camera_timed_track_step, game::camera::timed_track_step)
VS2_GAME_FUNCTION(0x0C0785C8, camera_follow_ball_step, game::camera::follow_ball_step)
VS2_GAME_FUNCTION(0x0C07848C, camera_follow_view_player_step, game::camera::follow_view_player_step)
VS2_GAME_FUNCTION(0x0C077F7A, camera_free_follow_hold_step, game::camera::free_follow_hold_step)
VS2_GAME_FUNCTION(0x0C0783CA, camera_ball_marker_view_step, game::camera::ball_marker_view_step)
VS2_GAME_FUNCTION(0x0C078514, camera_hold_on_player_step, game::camera::hold_on_player_step)
VS2_GAME_FUNCTION(0x0C078022, camera_follow_player_short_hold_step, game::camera::follow_player_short_hold_step)
VS2_GAME_FUNCTION(0x0C0780B2, camera_follow_player_long_hold_step, game::camera::follow_player_long_hold_step)
VS2_GAME_FUNCTION(0x0C0777FA, camera_free_follow_step, game::camera::free_follow_step)
VS2_GAME_FUNCTION(0x0C0780E6, camera_follow_player_heading_gap_step, game::camera::follow_player_heading_gap_step)
