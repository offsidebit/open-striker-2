// AI states 10, 12, 16 and 21 of the state table (state_dispatch.cpp) - each places the player (player_set_position)
// by the ball or by the focus player and then follows the target (player_follow_target_step) or steps toward it -
// and the probe helper of ai_state_probe_advance.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetPosition = 0x0C079B6A;     // player_set_position(player, x, y, z)
constexpr uint32_t kFollowTarget = 0x0C0789A0;    // player_follow_target_step(player, limit)
constexpr uint32_t kStepTowardLimited = 0x0C079E64;  // player_step_toward_target_limited(player, limit)

// Match context and the records it points to.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12, kCtxClock = 52, kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;            // word: the ball object
constexpr uint32_t kBallX = 8, kBallHeight = 16;  // floats
constexpr uint32_t kStateFocus = 176;             // word: player number of the focus player
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

// Player record.
constexpr uint32_t kPlayerPlaced = 92;   // u8: set to 1 (or cleared) by the states
constexpr uint32_t kPlayerCue = 93;      // u8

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

// State 10: the player checked for the frame (player_frame_check_target) gives the position - its x and z, at the
// height player_anim_rate_factor(target, player) - after the player's byte +92 is set; then the kick frames are
// counted and the player follows the target.
void state_10_frame_check_target(uint32_t player) {
    constexpr uint32_t kFrameCheckTarget = 0x0C0BAA86;  // player_frame_check_target(player) -> player record
    constexpr uint32_t kAnimRateFactor = 0x0C0BAB74;    // player_anim_rate_factor(target, player) -> float
    constexpr uint32_t kCountKickFrames = 0x0C0BAB3C;   // player_count_kick_frames(player)
    {
        const GuestFrame frame(12);   // r13, r12 and pr
        const uint32_t target = call_game<uint32_t>(kFrameCheckTarget, player);
        store<uint8_t>(player + kPlayerPlaced, 1);
        const float height = call_game<float>(kAnimRateFactor, target, player);
        call_game(kSetPosition, player, load<float>(target + kPlayerX), height, load<float>(target + kPlayerZ));
        call_game(kCountKickFrames, player);
    }
    tail_call_game(kFollowTarget, player, kStepLimit);
}

// State 16: sets the player's byte +92; with his byte +205 at 5 or the clock phase (s16 +16) at 10 or 17 the player
// is placed on the focus player at height 1.2, else on the ball's x (beyond 55.24 either way it becomes +55.24, a
// quirk of the original) and height (+16) at y 0.5. Then the player follows the target.
void state_16_follow_step(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerMode = 205, kClockPhase = 16;
    const float kFocusHeight = 0x1.333332p+0f;   // 1.2 (0x3F999999)
    {
        const GuestFrame frame(20);   // r13, r12, pr and 8 bytes of locals
        const int32_t phase = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase);
        store<uint8_t>(player + kPlayerPlaced, 1);
        float x, y, z;
        if (load<uint8_t>(player + kPlayerMode) == 5 || phase == 10 || phase == 17) {
            const uint32_t state = load<uint32_t>(context.address + kCtxState);
            const uint32_t focus = load<uint32_t>(context.address + kCtxPlayers +
                                                  4 * load<uint32_t>(state + kStateFocus));
            z = load<float>(focus + kPlayerZ);
            y = kFocusHeight;
            x = load<float>(focus + kPlayerX);
        } else {
            const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
            store<uint32_t>(frame[4], world);
            const uint32_t object = load<uint32_t>(world + kWorldBall);
            store<uint32_t>(frame[0], object);
            const float ballX = load<float>(object + kBallX);
            x = std::fabs(ballX) > kBallXLimit ? kBallXLimit : ballX;
            z = load<float>(ball(context) + kBallHeight);
            y = kHalf;
        }
        call_game(kSetPosition, player, x, y, z);
    }
    tail_call_game(kFollowTarget, player, kStepLimit);
}

// State 12: clears the player's byte +92 and, in options mode 2 with the options bytes +50 and +86 different, sets
// his byte +93. In clock phases 1 and 12 (s16 +8), when the side of options byte +10 (0 or 1) is behind (+50 below
// +86 for side 0, above it for side 1), the player's floats +0, +4, +8 drift (x by 0.06 toward the ball's side, +4
// up by 0.03, +8 down by 0.02 while positive). The player is then placed at the clamped ball x, height 0.5 and the
// ball's +16; in those phases, with that side not ahead, the player steps toward the target (limit 1), else he
// follows it.
void state_12_step_toward_limited(uint32_t player, ContextPointer context) {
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
        const GuestFrame frame(8);   // r13 and pr
        store<uint8_t>(player + kPlayerPlaced, 0);
        if (load<uint8_t>(options + kOptionsMode) == 2 &&
            load<int8_t>(options + kOptionsLevelA) != load<int8_t>(options + kOptionsLevelB))
            store<uint8_t>(player + kPlayerCue, 1);
        const float x = clamped_ball_x(context);
        if (phaseCounts()) {
            const bool behind = side() == 0 ? levelA() < levelB() : side() == 1 && levelA() > levelB();
            if (behind) {
                float driftX = load<float>(player + 0);
                float up = load<float>(player + 4);
                float down = load<float>(player + 8);
                if (0.0f > x)
                    driftX -= kDriftX;
                else
                    driftX += kDriftX;
                if (down > 0.0f) down -= kDriftDown;
                store<float>(player + 0, driftX);
                up += kDriftUp;
                store<float>(player + 4, up);
                store<float>(player + 8, down);
            }
        }
        call_game(kSetPosition, player, x, kHalf, load<float>(ball(context) + kBallHeight));
        step = false;
        if (phaseCounts()) {
            if (side() == 0)
                step = !(levelA() > levelB());
            else
                step = side() != 1 || levelA() >= levelB();
        }
    }
    if (step)
        tail_call_game(kStepTowardLimited, player, 1.0f);
    else
        tail_call_game(kFollowTarget, player, kStepLimit);
}

// State 21: clears the player's byte +92. Until the clock's frame count (+32) reaches 300 the player's floats +0
// (toward +-70 on the ball's side), +4 (up to 15), +8 (down to -2) and +40 (the height, up to 15) move by 0.01; the
// player is placed at the clamped ball x, that height and the ball's +16, follows the target, and the floats +0, +4,
// +8 are stored afterwards. From frame 300 on he is placed at height 0 and follows the target.
void state_21_follow_pose(uint32_t player, ContextPointer context) {
    constexpr uint32_t kClockFrames = 32, kPlayerHeight = 40;
    constexpr int32_t kSettleFrames = 300;
    constexpr float kDrift = 0.01f, kSideLimit = 70.0f, kLowLimit = -2.0f, kHighLimit = 15.0f;
    constexpr uint32_t kFrameBytes = 24;   // r13, fr12-fr15 and pr
    float side = load<float>(player + 0);
    float rise = load<float>(player + 4);
    float sink = load<float>(player + 8);
    float height = load<float>(player + kPlayerHeight);
    store<uint8_t>(player + kPlayerPlaced, 0);
    const float x = clamped_ball_x(context);
    if (load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockFrames) >= kSettleFrames) {
        {
            const GuestFrame frame(kFrameBytes);
            call_game(kSetPosition, player, x, 0.0f, load<float>(ball(context) + kBallHeight));
        }
        tail_call_game(kFollowTarget, player, kStepLimit);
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
    const GuestFrame frame(kFrameBytes);
    call_game(kSetPosition, player, x, height, load<float>(ball(context) + kBallHeight));
    call_game(kFollowTarget, player, kStepLimit);
    store<float>(player + 0, side);
    store<float>(player + 4, rise);
    store<float>(player + 8, sink);
}

// For the pair of probe objects `first` (id +68 = 628) and `second` (id 629): their weights +1192 become 1, or - with
// the first one's float +1184 between 30 and 120 - (120 - (own +1184 - mean of both)) / 120.
void state_probe_helper(uint32_t first, uint32_t second) {
    constexpr uint32_t kProbeId = 68, kProbeValue = 1184, kProbeWeight = 1192;
    constexpr int32_t kFirstId = 628, kSecondId = 629;
    constexpr float kLow = 30.0f, kHigh = 120.0f;
    if (load<int16_t>(first + kProbeId) != kFirstId || load<int16_t>(second + kProbeId) != kSecondId) return;
    const float a = load<float>(first + kProbeValue);
    const float b = load<float>(second + kProbeValue);
    const float mean = (a + b) * kHalf;
    float firstWeight = 1.0f, secondWeight = 1.0f;
    if (a > kLow && kHigh > a) {
        secondWeight = (kHigh - (b - mean)) / kHigh;
        firstWeight = (kHigh - (a - mean)) / kHigh;
    }
    store<float>(first + kProbeWeight, firstWeight);
    store<float>(second + kProbeWeight, secondWeight);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9F46, ai_state_10_frame_check_target, game::player::state_10_frame_check_target)
VS2_GAME_FUNCTION(0x0C0B9F82, ai_state_16_follow_step, game::player::state_16_follow_step)
VS2_GAME_FUNCTION(0x0C0BA4BC, ai_state_12_step_toward_limited, game::player::state_12_step_toward_limited)
VS2_GAME_FUNCTION(0x0C0BA638, ai_state_21_follow_pose, game::player::state_21_follow_pose)
VS2_GAME_FUNCTION(0x0C0BC33C, ai_state_probe_helper, game::player::state_probe_helper)
