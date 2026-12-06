// State steps 7, 8, 17 and 22 of the camera-following records (player/ai/state_dispatch.cpp runs them through its
// handler table). States 7 and 8 arm a hold when the ball gets away from the followed player and hand over to
// player_follow_state_step; states 17 and 22 are timed camera moves driven by the clock's elapsed frames, with screen
// fades at fixed moments.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFollowStateStep = 0x0C0789CC;   // player_follow_state_step(self, value, time, b95, b102)
constexpr uint32_t kSetPosition = 0x0C079B6A;       // player_set_position(self, x, y, z)
constexpr uint32_t kStepTowardTarget = 0x0C079E64;  // player_step_toward_target_limited(self, limit)
constexpr uint32_t kBallDistance = 0x0C0F1B50;      // ball_dist_from_point(point) -> non-zero when far; reads r14
constexpr uint32_t kBallInReach = 0x0C0F1B24;       // player_ball_in_reach_or_wide(point) -> non-zero; reads r14
constexpr uint32_t kCachedPosition = 0x0C07352E;    // obj_get_cached_pos_3978(world, &x, &y, &z) -> 0 / 1
constexpr uint32_t kFadeReset = 0x0C08F618;         // screen_fade_reset()
constexpr uint32_t kFadeStart = 0x0C08F6A6;         // screen_fade_start(mode, frames)

constexpr uint32_t kFadeBlock = 0x0C2E1F84;  // the screen fade block; word +4 set directly by state 22
constexpr uint32_t kFadeBlockWord = 4;

// The camera-following record.
constexpr uint32_t kTargetX = 0, kTargetY = 4, kTargetZ = 8;  // floats: the point it looks at
constexpr uint32_t kHoldActive = 92;  // u8: 1 while a hold runs
constexpr uint32_t kHoldTime = 100;   // s16

// The match context (r14) and the records it points to.
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxOptions = 12;
constexpr uint32_t kCtxControl = 24;  // the control record; its word +0 points to the followed player's reference
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kFollowedNumber = 792;   // word in the followed reference
constexpr uint32_t kPlayerAction = 3328;    // word: the player's action record
constexpr uint32_t kActionCode = 766;       // u8 in the action record
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kWorldStage = 4;         // s32
constexpr uint32_t kWorldOwner = 14504;     // word: the ball owner's number
constexpr uint32_t kWorldHolderA = 14736;   // word: -2 when nobody
constexpr uint32_t kWorldHolderB = 14752;   // word: -2 when nobody
constexpr uint32_t kClockSubState = 8;      // s16
constexpr uint32_t kClockPhase = 16;        // s16
constexpr uint32_t kClockElapsed = 32;      // s32: frames of the clock
constexpr uint32_t kOptionsTeam = 10;       // s8: the team of state 22's shots
constexpr uint32_t kOptionsMode = 11;       // u8: mode 4 delays state 17 by 1440 frames

constexpr int32_t kNobody = -2;

// State 17's orbit: an angle, a height and a lift.
constexpr uint32_t kOrbitAngle = 0x0C192898;   // s16
constexpr uint32_t kOrbitHeight = 0x0C19289C;  // float
constexpr uint32_t kOrbitLift = 0x0C1928A0;    // float
// State 22's two angles and two drifting offsets.
constexpr uint32_t kShotAngleA = 0x0C1928A4;   // s16, +48 per frame
constexpr uint32_t kShotAngleB = 0x0C1928A6;   // s16, -24 per frame
constexpr uint32_t kShotDriftA = 0x0C1928A8;   // float
constexpr uint32_t kShotDriftB = 0x0C1928AC;   // float

int32_t elapsed(ContextPointer context) {
    return load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockElapsed);
}

void set_position(uint32_t self, float x, float y, float z) { call_game<void>(kSetPosition, self, x, y, z); }
void step_toward_target(uint32_t self, float limit) { call_game<void>(kStepTowardTarget, self, limit); }

void set_target(uint32_t self, float x, float y, float z) {
    store<float>(self + kTargetX, x);
    store<float>(self + kTargetY, y);
    store<float>(self + kTargetZ, z);
}

void add_float(uint32_t address, float step) { store<float>(address, load<float>(address) + step); }

void restart_fade(int32_t mode, int32_t frames) {
    call_game<void>(kFadeReset);
    call_game<void>(kFadeStart, mode, frames);
}

uint32_t player_at(ContextPointer context, int32_t index) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(index));
}

}  // namespace

// 0C078238 (state 7): arms the hold (+100 = 1) when the followed player's action code is 48, 4 or 11 and the ball's
// owner is somebody else; otherwise when nobody holds the ball (B) and it is far from the control point, or - past
// stage 10 with nobody holding it (A) - when the world's cached position is unknown or more than 9.1 off in z. Then
// the follow step runs with 10.75 (hold running) or 7, time 53 and bytes -2 and 3.
void ball_check_state(uint32_t self, ContextPointer context) {
    constexpr uint8_t kCodeA = 48, kCodeB = 4, kCodeC = 11;
    constexpr int32_t kStageLimit = 10;
    constexpr float kWideZ = 0x1.233332p+3f;  // 9.1 (0x41119999)
    const GuestFrame frame(20);  // r13, the return address and the cached position (z +0, x +4, y +8)
    const uint32_t control = load<uint32_t>(context.address + kCtxControl);
    const uint32_t followed = load<uint32_t>(load<uint32_t>(control) + kFollowedNumber);
    const uint32_t player = player_at(context, static_cast<int32_t>(followed & 0xFF));
    const uint8_t code = load<uint8_t>(load<uint32_t>(player + kPlayerAction) + kActionCode);
    bool arm;
    if (code == kCodeA || code == kCodeB || code == kCodeC) {
        arm = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldOwner) != (followed & 0xFF);
    } else if (load<int32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldHolderB) == kNobody &&
               call_game<int32_t>(kBallDistance, load<uint32_t>(context.address + kCtxControl)) != 0) {
        arm = true;
    } else {
        const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
        if (!(load<int32_t>(world + kWorldStage) > kStageLimit) ||
            load<int32_t>(world + kWorldHolderA) != kNobody) {
            arm = false;
        } else if (call_game<int32_t>(kCachedPosition, world, frame[4], frame[8], frame[0]) == 0) {
            arm = true;
        } else {
            arm = std::fabs(load<float>(frame[0])) > kWideZ;
        }
    }
    if (arm) store<int16_t>(self + kHoldTime, 1);
    const float value = load<uint8_t>(self + kHoldActive) == 1 ? 10.75f : 7.0f;
    call_game<void>(kFollowStateStep, self, value, 53, -2, 3);
}

// 0C078330 (state 8): arms the hold when nobody holds the ball (B) and it is in reach or wide of the control point,
// then hands over to the follow step with 15 (hold time 1 or clock phase 16) or 7, time 70 and bytes -2 and 3.
void ball_reach_state(uint32_t self, ContextPointer context) {
    constexpr int16_t kPhaseWide = 16;
    {
        const GuestFrame frame(8);  // r13 and the return address
        if (load<int32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldHolderB) == kNobody &&
            call_game<int32_t>(kBallInReach, load<uint32_t>(context.address + kCtxControl)) != 0) {
            store<int16_t>(self + kHoldTime, 1);
        }
    }
    const bool wide = load<int16_t>(self + kHoldTime) == 1 ||
                      load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == kPhaseWide;
    tail_call_game<void>(kFollowStateStep, self, wide ? 15.0f : 7.0f, 70, -2, 3);
}

// 0C077334 (state 17): with `base` 1440 in options mode 4 (else 0), the camera sits at (5, 0.7, 34) past base + 240
// frames (looking at (5 or -2, 1.2, 42 or 39) by the clock's sub-state), at (-5.4 or -5, 0.7, 34) past base (looking
// at (-5.4 or 2, 1.2, 42 or 39.7), the orbit reset to angle 0, height 1.2 and lift 0.5), and before that rises: past
// 960 at (0, lift, 0) looking at (-2, height, 37), past 480 drifting from (0, 0, 0), and below 480 orbiting the point
// at 32 units, with a fade in at `base` and a fade out at frame 30.
void timed_orbit_state(uint32_t self, ContextPointer context) {
    constexpr int32_t kDelayedMode = 4, kDelay = 1440, kSettle = 240;
    constexpr int32_t kRiseLate = 960, kRiseEarly = 480, kFadeOutFrame = 30;
    constexpr float kHeight = 0.7f;                  // 0x3F333333
    constexpr float kTargetHeight = 0x1.333332p+0f;  // 1.2 (0x3F999999)
    constexpr float kDepth = 34.0f;
    constexpr float kOrbitRadius = 32.0f;
    constexpr float kHeightStep = 0x1.47ae14p-6f;    // 0.02 (0x3CA3D70A)
    const GuestFrame frame(44);  // r10..r13, fr12..fr15, the return address and the orbit's sine and cosine
    const int32_t base = load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsMode) == kDelayedMode
                             ? kDelay
                             : 0;
    if (elapsed(context) > base + kSettle) {
        const bool first = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockSubState) == 1;
        set_position(self, 5.0f, kHeight, kDepth);
        step_toward_target(self, 1.0f);
        if (first) {
            set_target(self, 5.0f, kTargetHeight, 42.0f);
        } else {
            set_target(self, -2.0f, kTargetHeight, 39.0f);
        }
        return;
    }
    if (elapsed(context) > base) {
        constexpr float kLeftX = -0x1.599998p+2f;    // -5.4 (0xC0ACCCCC)
        constexpr float kFarDepth = 0x1.3d9998p+5f;  // 39.7 (0x421ECCCC)
        if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockSubState) == 1) {
            set_position(self, kLeftX, kHeight, kDepth);
            step_toward_target(self, 1.0f);
            set_target(self, kLeftX, kTargetHeight, 42.0f);
        } else {
            set_position(self, -5.0f, kHeight, kDepth);
            step_toward_target(self, 1.0f);
            set_target(self, 1.0f + 1.0f, kTargetHeight, kFarDepth);
        }
        store<int16_t>(kOrbitAngle, 0);
        store<float>(kOrbitHeight, kTargetHeight);
        store<float>(kOrbitLift, 0.5f);
        return;
    }
    if (elapsed(context) > kRiseLate) {
        constexpr float kLiftStep = 0x1.999998p-6f;  // 0.025 (0x3CCCCCCC)
        store<float>(self + kTargetX, -2.0f);
        store<uint32_t>(self + kTargetY, load<uint32_t>(kOrbitHeight));
        store<float>(self + kTargetZ, 37.0f);
        set_position(self, 0.0f, load<float>(kOrbitLift), 0.0f);
        step_toward_target(self, 1.0f);
        add_float(kOrbitLift, kLiftStep);
        add_float(kOrbitHeight, kHeightStep);
        return;
    }
    if (elapsed(context) > kRiseEarly) {
        constexpr float kDriftX = 0x1.47ae14p-6f;    // 0.02 (0x3CA3D70A)
        constexpr float kDriftY = 0x1.47ae14p-7f;    // 0.01 (0x3C23D70A)
        constexpr float kDriftZ = 0x1.1eb85p-4f;     // 0.07 (0x3D8F5C28)
        store<float>(self + kTargetX, load<float>(self + kTargetX) - kDriftX);
        store<float>(self + kTargetY, load<float>(self + kTargetY) + kDriftY);
        store<float>(self + kTargetZ, load<float>(self + kTargetZ) - kDriftZ);
        set_position(self, 0.0f, 0.0f, 0.0f);
        step_toward_target(self, 1.0f);
        store<float>(kOrbitLift, 1.0f + 1.0f);
        store<float>(kOrbitHeight, 1.0f + 1.0f);
        return;
    }
    constexpr int16_t kOrbitStep = 48;
    constexpr float kLiftStep = 0x1.47ae14p-6f;      // 0.02 (0x3CA3D70A)
    constexpr float kOrbitHeightStep = 0x1.a9fbe6p-7f;  // 0.013 (0x3C54FDF3)
    const math::SineCosine orbit = math::fsca_sin_cos(load<uint16_t>(kOrbitAngle));
    store<float>(frame[0], orbit.sin);
    store<float>(frame[4], orbit.cos);
    store<int16_t>(kOrbitAngle, static_cast<int16_t>(load<int16_t>(kOrbitAngle) + kOrbitStep));
    if (elapsed(context) == base) restart_fade(1, kFadeOutFrame);
    set_position(self, 0.0f, load<float>(kOrbitLift), 0.0f);
    step_toward_target(self, 1.0f);
    store<float>(self + kTargetX, orbit.cos * kOrbitRadius);
    store<uint32_t>(self + kTargetY, load<uint32_t>(kOrbitHeight));
    store<float>(self + kTargetZ, orbit.sin * kOrbitRadius);
    add_float(kOrbitLift, kLiftStep);
    add_float(kOrbitHeight, kOrbitHeightStep);
    if (elapsed(context) == kFadeOutFrame) restart_fade(0, kFadeOutFrame);
}

// 0C0778CE (state 22): a sequence of shots of the options' team (players team * 11 and team * 11 + 5), picked by the
// clock's elapsed frames: two circling shots of a player past 6000 and 5000, a drifting wide shot past 4000, a shot
// of the second player past 1500 and 1080, then fixed shots of the goal. The angles turn by +48 and -24 every frame;
// the step limit is 1e-6 past 1080 frames and 0.1 after, and fades run at fixed frames (the countdown starts high).
void timed_shots_state(uint32_t self, ContextPointer context) {
    constexpr float kNear = 7.0f;
    constexpr float kHeight = 0x1.b33332p+0f;  // 1.7 (0x3FD99999)
    const GuestFrame frame(44);  // r9..r13, the return address, MACL and the two angles' sines and cosines
    const math::SineCosine a = math::fsca_sin_cos(load<uint16_t>(kShotAngleA));
    store<float>(frame[0], a.sin);
    store<float>(frame[4], a.cos);
    const math::SineCosine b = math::fsca_sin_cos(load<uint16_t>(kShotAngleB));
    store<float>(frame[8], b.sin);
    store<float>(frame[12], b.cos);
    const int32_t team = load<int8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsTeam);
    const int32_t first = static_cast<int16_t>(team) * 11;  // muls.w (MACL is saved and restored around the body)
    const float nearCos = a.cos * kNear;

    float x, y = kHeight, z;
    if (elapsed(context) > 6000) {
        const uint32_t player = player_at(context, first);
        x = load<float>(player + kPlayerX);
        z = load<float>(player + kPlayerZ);
        store<float>(self + kTargetX, x + nearCos);
        store<float>(self + kTargetY, 0x1.333332p-2f);  // 0.3 (0x3E999999)
        store<float>(self + kTargetZ, kNear * a.sin + load<float>(player + kPlayerZ));
        store<float>(kShotDriftB, 0.0f);
        store<float>(kShotDriftA, 0.0f);
    } else if (elapsed(context) > 5000) {
        constexpr float kFar = 9.0f;
        const uint32_t player = player_at(context, first + 5);
        x = load<float>(player + kPlayerX);
        z = load<float>(player + kPlayerZ);
        store<float>(self + kTargetX, kFar * a.cos + x);
        store<float>(self + kTargetY, 0x1.533332p+2f);  // 5.3 (0x40A99999)
        store<float>(self + kTargetZ, kFar * a.sin + load<float>(player + kPlayerZ));
    } else if (elapsed(context) > 4000) {
        x = load<float>(kShotDriftA) + 16.0f;
        y = 2.5f;
        z = 30.0f;
        store<float>(self + kTargetX, load<float>(kShotDriftB) + -13.0f);
        store<float>(self + kTargetY, 0x1.199998p+0f);  // 1.1 (0x3F8CCCCC)
        store<float>(self + kTargetZ, 11.0f);
        store<float>(kShotDriftA, load<float>(kShotDriftA) - 0x1.16872ap-6f);  // 0.017 (0x3C8B4395)
        store<float>(kShotDriftB, load<float>(kShotDriftB) + 0x1.ba5e34p-6f);  // 0.027 (0x3CDD2F1A)
    } else if (elapsed(context) > 1500) {
        const uint32_t player = player_at(context, first + 5);
        x = load<float>(player + kPlayerX);
        y = 0x1.cccccc0p+0f;  // 1.8 (0x3FE66666)
        z = load<float>(player + kPlayerZ);
        store<float>(self + kTargetX, kNear * b.cos + x);
        store<float>(self + kTargetY, 4.0f * a.sin + 0x1.066666p+2f);  // 4.1 (0x40833333)
        store<float>(self + kTargetZ, kNear * b.sin + load<float>(player + kPlayerX));
        store<float>(kShotDriftB, 0.0f);
        store<float>(kShotDriftA, 0.0f);
    } else if (elapsed(context) > 1080) {
        const float drift = load<float>(kShotDriftA);
        const uint32_t player = player_at(context, first + 5);
        x = load<float>(player + kPlayerX);
        z = load<float>(player + kPlayerZ);
        y = drift + 1.5f;
        store<float>(self + kTargetX, x + nearCos);
        store<float>(self + kTargetZ, kNear * a.sin + load<float>(player + kPlayerZ));
        store<float>(kShotDriftA, load<float>(kShotDriftA) + 0x1.0624dcp-6f);  // 0.016 (0x3C83126E)
    } else {
        constexpr float kGoalX = 0x1.44ccccp+5f;   // 40.6 (0x42226666)
        constexpr float kGoalSideZ = 0x1.333332p+1f;  // 2.4 (0x40199999)
        constexpr float kGoalPostZ = 0x1.999998p-1f;  // 0.8 (0x3F4CCCCC)
        x = 50.0f;
        if (elapsed(context) > 780) {
            z = -kGoalPostZ;
            set_target(self, kGoalX, 0.5f, kGoalSideZ);
        } else if (elapsed(context) > 480) {
            z = kGoalPostZ;
            set_target(self, kGoalX, 0.5f, -kGoalSideZ);
        } else {
            z = 0.0f;
            set_target(self, 0x1.2ccccc0p+5f, 0x1.333332p+0f, 0.0f);  // 37.6 (0x42166666), 1.2 (0x3F999999)
        }
    }

    store<int16_t>(kShotAngleA, static_cast<int16_t>(load<int16_t>(kShotAngleA) + 48));
    store<int16_t>(kShotAngleB, static_cast<int16_t>(load<int16_t>(kShotAngleB) - 24));
    set_position(self, x, y, z);
    step_toward_target(self, elapsed(context) > 1080 ? 0x1.0c6f7ap-20f : 0x1.999998p-4f);  // 1e-6, 0.1

    constexpr int32_t kFrames = 200;
    if (elapsed(context) == 6900) restart_fade(3, kFrames);
    if (elapsed(context) == 4150) restart_fade(0, 150);
    if (elapsed(context) == 4000) restart_fade(1, kFrames);
    if (elapsed(context) == 3720) restart_fade(2, kFrames);
    if (elapsed(context) == 3600) store<uint32_t>(kFadeBlock + kFadeBlockWord, 30000);
    if (elapsed(context) == 1220) {
        store<uint32_t>(kFadeBlock + kFadeBlockWord, 0);
        call_game<void>(kFadeStart, 4, kFrames);
    }
    if (elapsed(context) == kFrames) call_game<void>(kFadeStart, 0, kFrames);
    if (elapsed(context) == 1) {
        restart_fade(2, 1);
        store<int16_t>(kShotAngleB, 0);
        store<int16_t>(kShotAngleA, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078238, player_state_7_ball_check, game::player::ball_check_state)
VS2_GAME_FUNCTION(0x0C078330, player_state_8_ball_reach, game::player::ball_reach_state)
VS2_GAME_FUNCTION(0x0C077334, player_update_fade_and_position, game::player::timed_orbit_state)
VS2_GAME_FUNCTION(0x0C0778CE, player_update_step_by_state, game::player::timed_shots_state)
