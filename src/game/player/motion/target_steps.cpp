// Target steps of player_act_submit_vel_dispatch: each hands a target point, a kind and a heading word for the
// player's action record (player word +0xD00) to the target setter (0C0C869C) and returns 7.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// player_set_target_pos_nudge @0C0DC3E4 (player/ai/submit_targets.cpp): the body 0C0DFA8A repeats instruction by
// instruction.
int32_t set_target_from_anim_step(uint32_t player, ContextPointer context);

namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(record, kind, word, x, z)

constexpr uint32_t kPlayerSide = 14;      // s8: index into the context's teams
constexpr uint32_t kPlayerHeading = 44;   // word
constexpr uint32_t kPlayerX = 1136;       // float
constexpr uint32_t kRecordNudgeZ = 516;   // float in the action record

constexpr uint32_t kTeamLineX = 72;       // float: scaled by 52 for the tail step
constexpr uint32_t kTeamBallLineX = 76;   // float: added to the ball's x for the medium step
constexpr uint32_t kTeamHeading = 102;    // u16

constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxFocus = 28;        // pointer: record whose byte +204 picks the team's heading
constexpr uint32_t kFocusTeamHeading = 204;
constexpr uint32_t kWorldBall = 14488;    // pointer: the ball
constexpr uint32_t kBallX = 8, kBallZ = 16;  // floats

constexpr int32_t kSubmitted = 7;

constexpr float kWideBall = 0x1.647AEp+1f;     // 2.785 (0x40323D70): the ball's |z| beyond which it is "wide"
constexpr float kHalfLength = 52.5f;           // 0x42520000
constexpr float kWideOffset = 1.5f;            // moves the target back towards the middle
constexpr float kTailScale = 52.0f;            // 0x42500000
constexpr float kTailZ = 0x1.90A3D6p+2f;       // 6.26 (0x40C851EB)

uint32_t action_record(uint32_t player) { return load<uint32_t>(player + Player::kTeamPointer); }

uint32_t team_of(ContextPointer context, uint32_t player) {
    return MatchContext(context).team(load<int8_t>(player + kPlayerSide));
}

}  // namespace

// player_target_step_small @0C0DF600: targets (kind 1) the point (0, 0), with the team's heading (+102) when the
// focus record's byte +204 is 1 and the player's heading word otherwise.
int32_t target_step_small(uint32_t player, ContextPointer context) {
    const GuestFrame frame(12);  // r13, fr15 and the return address
    const uint32_t record = action_record(player);
    const uint32_t focus = load<uint32_t>(context.address + kCtxFocus);
    const uint32_t heading = load<uint8_t>(focus + kFocusTeamHeading) == 1
                                 ? uint32_t{load<uint16_t>(team_of(context, player) + kTeamHeading)}
                                 : load<uint32_t>(player + kPlayerHeading);
    call_game<void>(kSetTargetPos, record, 1, heading, 0.0f, 0.0f);
    return kSubmitted;
}

// player_target_step_medium @0C0DF920: targets (kind 4, the player's heading word) the ball's x plus the team's +76
// and the ball's z; a wide ball (|z| > 2.785) with the player inside the half length (|x| < 52.5) has the z moved
// 1.5 back towards the middle.
int32_t target_step_medium(uint32_t player, ContextPointer context) {
    const GuestFrame frame(24);  // r13, fr15, the return address and 12 bytes of locals
    const uint32_t record = action_record(player);
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    float z = load<float>(ball + kBallZ);
    if (std::fabs(z) > kWideBall && kHalfLength > std::fabs(load<float>(player + kPlayerX))) {
        z += z > 0.0f ? -kWideOffset : kWideOffset;
    }
    const float x = 1.0f * load<float>(team_of(context, player) + kTeamBallLineX) + load<float>(ball + kBallX);
    call_game<void>(kSetTargetPos, record, 4, load<uint32_t>(player + kPlayerHeading), x, z);
    return kSubmitted;
}

// player_target_pose_nudge @0C0DFA0A: targets (kind 1, the player's heading word) the player's own x and the action
// record's z at +516.
int32_t target_pose_nudge(uint32_t player) {
    const GuestFrame frame(12);  // r12, r13 and the return address
    const uint32_t record = action_record(player);
    const float z = load<float>(record + kRecordNudgeZ);
    call_game<void>(kSetTargetPos, record, 1, load<uint32_t>(player + kPlayerHeading), load<float>(player + kPlayerX), z);
    return kSubmitted;
}

// player_target_step_tail @0C0DFACC: targets (kind 3, the player's heading word) the team's +72 times 52, at z 6.26.
int32_t target_step_tail(uint32_t player, ContextPointer context) {
    const GuestFrame frame(8);  // r13 and the return address
    const uint32_t record = action_record(player);
    const float x = load<float>(team_of(context, player) + kTeamLineX) * kTailScale;
    call_game<void>(kSetTargetPos, record, 3, load<uint32_t>(player + kPlayerHeading), x, kTailZ);
    return kSubmitted;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DF600, player_target_step_small, game::player::target_step_small)
VS2_GAME_FUNCTION(0x0C0DF920, player_target_step_medium, game::player::target_step_medium)
VS2_GAME_FUNCTION(0x0C0DFA0A, player_target_pose_nudge, game::player::target_pose_nudge)
VS2_GAME_FUNCTION(0x0C0DFA8A, player_target_pose_nudge_alt, game::player::set_target_from_anim_step)
VS2_GAME_FUNCTION(0x0C0DFACC, player_target_step_tail, game::player::target_step_tail)
