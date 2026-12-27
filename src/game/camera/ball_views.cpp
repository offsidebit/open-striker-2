// States 10, 12, 16 and 21 of the camera (state_dispatch.cpp): each sets the aim target (camera_set_aim_target) by the
// ball or by the focus player and then follows it (camera_follow_aim_target) or steps toward it.
#include <cmath>
#include <cstdint>

#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ball/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::camera {

namespace {

// Match context and the records it points to.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12, kCtxClock = 52, kCtxPlayers = 196;

constexpr uint32_t kWorldBall = 14488;            // word: the ball object
constexpr uint32_t kBallX = 8, kBallHeight = 16;  // floats
constexpr uint32_t kStateFocus = 176;             // word: player number of the focus player
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
const float kStepLimit = 0x1.0c6f7ap-20f;   // 1e-6 (0x358637BD)
const float kBallXLimit = 0x1.b9eb84p+5f;   // 55.24 (0x425CF5C2)
constexpr float kHalf = 0.5f;

uint32_t ball(ContextPointer context) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
}

// The ball's x, kept inside +-55.24 (each bound read against a fresh load of the ball's x, as the original does).
float clamped_ball_x(ContextPointer context) {
    float x = load<float>(ball(context) + kBallX);
    if (load<float>(ball(context) + kBallX) > kBallXLimit) {
        x = kBallXLimit;
    } else if (-kBallXLimit > load<float>(ball(context) + kBallX)) {
        x = -kBallXLimit;
    }
    return x;
}

}  // namespace

// State 10: the player checked for the frame (camera_action_view_player) gives the aim target - its x and z, at the
// height camera_action_view_height gives for it - after the camera's hold byte +92 is set; then the kick frames are
// counted and the camera follows the target.
void action_view_step(camera::CameraRecord& cam) {
    {
        const uint32_t target = call::camera_action_view_player(cam);
        cam.holding = 1;
        const float height = call::camera_action_view_height(target, cam);
        call::camera_set_aim_target(cam, load<float>(target + kPlayerX), height, load<float>(target + kPlayerZ));
        call::camera_count_kick_frames(cam);
    }
    call::camera_follow_aim_target.tail(cam, kStepLimit);
}

// State 16: sets the camera's hold byte +92; with its stance (+205) at 5 or the clock phase (s16 +16) at 10 or 17 the
// aim target is put on the focus player at height 1.2, else on the ball's x (beyond 55.24 either way it becomes
// +55.24, a quirk of the original) and height (+16) at y 0.5. Then the camera follows the target.
void focus_player_view_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kClockPhase = 16;
    const float kFocusHeight = 0x1.333332p+0f;   // 1.2 (0x3F999999)
    {
        const int32_t phase = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase);
        cam.holding = 1;
        float x, y, z;
        if (cam.stance == 5 || phase == 10 || phase == 17) {
            const uint32_t state = load<uint32_t>(context.address + kCtxState);
            const uint32_t focus = load<uint32_t>(context.address + kCtxPlayers +
                                                  4 * load<uint32_t>(state + kStateFocus));
            z = load<float>(focus + kPlayerZ);
            y = kFocusHeight;
            x = load<float>(focus + kPlayerX);
        } else {
            const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
            const uint32_t object = load<uint32_t>(world + kWorldBall);
            const float ballX = load<float>(object + kBallX);
            x = std::fabs(ballX) > kBallXLimit ? kBallXLimit : ballX;
            z = load<float>(ball(context) + kBallHeight);
            y = kHalf;
        }
        call::camera_set_aim_target(cam, x, y, z);
    }
    call::camera_follow_aim_target.tail(cam, kStepLimit);
}

// State 12: clears the camera's hold byte +92 and, in options mode 2 with the options bytes +50 and +86 different, sets
// its byte +93. In clock phases 1 and 12 (s16 +8), when the side of options byte +10 (0 or 1) is behind (+50 below
// +86 for side 0, above it for side 1), the camera's eye (+0, +4, +8) drifts (x by 0.06 toward the ball's side, +4
// up by 0.03, +8 down by 0.02 while positive). The aim target is then put at the clamped ball x, height 0.5 and the
// ball's +16; in those phases, with that side not ahead, the camera steps toward the target (limit 1), else it
// follows it.
void time_up_view_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kOptionsMode = 9, kOptionsSide = 10, kOptionsLevelA = 50, kOptionsLevelB = 86;
    constexpr uint32_t kClockPhase = 8;
    constexpr float kDriftX = 0.06f, kDriftUp = 0.03f, kDriftDown = 0.02f;
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    const auto phaseCounts = [&] {
        const int32_t phase = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase);
        return phase == 1 || phase == 12;
    };
    const auto levelA = [&] { return static_cast<uint8_t>(load<int8_t>(options + kOptionsLevelA)); };
    const auto levelB = [&] { return static_cast<uint8_t>(load<int8_t>(options + kOptionsLevelB)); };
    const auto side = [&] { return load<int8_t>(options + kOptionsSide); };
    bool step;
    {
        cam.holding = 0;
        if (load<uint8_t>(options + kOptionsMode) == 2 &&
            load<int8_t>(options + kOptionsLevelA) != load<int8_t>(options + kOptionsLevelB))
            cam.limitsEasing = 1;
        const float x = clamped_ball_x(context);
        if (phaseCounts()) {
            const bool behind = side() == 0 ? levelA() < levelB() : side() == 1 && levelA() > levelB();
            if (behind) {
                float driftX = cam.eye.x;
                float up = cam.eye.y;
                float down = cam.eye.z;
                if (0.0f > x)
                    driftX -= kDriftX;
                else
                    driftX += kDriftX;
                if (down > 0.0f) down -= kDriftDown;
                cam.eye.x = driftX;
                up += kDriftUp;
                cam.eye.y = up;
                cam.eye.z = down;
            }
        }
        call::camera_set_aim_target(cam, x, kHalf, load<float>(ball(context) + kBallHeight));
        step = false;
        if (phaseCounts()) {
            if (side() == 0)
                step = !(levelA() > levelB());
            else
                step = side() != 1 || levelA() >= levelB();
        }
    }
    if (step)
        call::camera_step_aim.tail(cam, 1.0f);
    else
        call::camera_follow_aim_target.tail(cam, kStepLimit);
}

// State 21: clears the camera's hold byte +92. Until the clock's frame count (+32) reaches 300 the eye's +0
// (toward +-70 on the ball's side), +4 (up to 15), +8 (down to -2) and +40 (the aim height, up to 15) move by 0.01; the
// aim target is put at the clamped ball x, that height and the ball's +16, the camera follows it, and the eye's +0, +4,
// +8 are stored afterwards. From frame 300 on the target is at height 0 and the camera follows it.
void period_end_view_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kClockFrames = 32;
    constexpr int32_t kSettleFrames = 300;
    constexpr float kDrift = 0.01f, kSideLimit = 70.0f, kLowLimit = -2.0f, kHighLimit = 15.0f;
    float side = cam.eye.x;
    float rise = cam.eye.y;
    float sink = cam.eye.z;
    float height = cam.lookAtTarget.y;
    cam.holding = 0;
    const float x = clamped_ball_x(context);
    if (load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockFrames) >= kSettleFrames) {
        call::camera_set_aim_target(cam, x, 0.0f, load<float>(ball(context) + kBallHeight));
        call::camera_follow_aim_target.tail(cam, kStepLimit);
        return;
    }
    if (!(0.0f > x)) {
        if (kSideLimit > side) side += kDrift;
    } else if (side > -kSideLimit) {
        side -= kDrift;
    }
    if (sink > kLowLimit) sink -= kDrift;
    if (kHighLimit > rise) rise += kDrift;
    if (kHighLimit > height) height += kDrift;
    call::camera_set_aim_target(cam, x, height, load<float>(ball(context) + kBallHeight));
    call::camera_follow_aim_target(cam, kStepLimit);
    cam.eye.x = side;
    cam.eye.y = rise;
    cam.eye.z = sink;
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0B9F46, camera_action_view_step, game::camera::action_view_step)
VS2_GAME_FUNCTION(0x0C0B9F82, camera_focus_player_view_step, game::camera::focus_player_view_step)
VS2_GAME_FUNCTION(0x0C0BA4BC, camera_time_up_view_step, game::camera::time_up_view_step)
VS2_GAME_FUNCTION(0x0C0BA638, camera_period_end_view_step, game::camera::period_end_view_step)
