// A state step that follows the object selected by the match control record: it sets up a timed hold the first
// time, counts it down afterwards and, depending on the state byte (+0xB0), moves its position target onto the
// followed object or a world object before the usual camera and movement steps run.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetPosition = 0x0C079B6A;        // player_set_position(player, x, y, z)
constexpr uint32_t kSmoothFollow = 0x0C079968;       // camera_smooth_follow(player, rate)
constexpr uint32_t kStepTowardTarget = 0x0C079E64;   // player_step_toward_target_limited(player, limit)
constexpr uint32_t kUpdateMovement = 0x0C079F2C;     // player_update_movement(player)
constexpr uint32_t kClassifyTarget = 0x0C0794AE;     // camera_classify_target(player); uses the context

constexpr uint32_t kContextWorld = 0x04;         // context word: the world record
constexpr uint32_t kContextControl = 0x18;       // context word: address of the word holding the control record
constexpr uint32_t kContextPlayers = 0xC4;       // context: inline array of player record pointers
constexpr uint32_t kControlFollowed = 792;       // control record: index of the followed player
constexpr uint32_t kWorldObject = 14488;         // world: pointer to an object with a position
constexpr uint32_t kObjectX = 8, kObjectZ = 16;  // that object's floats

// Floats of the followed player.
constexpr uint32_t kFollowedA = 1136;   // used as the target x
constexpr uint32_t kFollowedB = 1144;   // its sign picks the side; also the base of the limits below
constexpr uint32_t kFollowedC = 1148;   // alternative target x
constexpr uint32_t kFollowedD = 1156;   // alternative target z

// Fields of the record this step runs for.
constexpr uint32_t kHoldActive = 92;    // u8: 1 while the hold runs
constexpr uint32_t kByte93 = 93;        // u8
constexpr uint32_t kTargetHeld = 94;    // u8: non-zero keeps the position target unchanged
constexpr uint32_t kByte95 = 95;        // u8
constexpr uint32_t kHoldTime = 100;     // s16: counts the hold down
constexpr uint32_t kByte102 = 102;      // u8
constexpr uint32_t kFloat120 = 120, kFloat124 = 124;
constexpr uint32_t kState = 176;        // s8: the state byte
constexpr uint32_t kLimitFarNegative = 180, kLimitFarPositive = 184;    // floats
constexpr uint32_t kLimitNearNegative = 188, kLimitNearPositive = 192;  // floats

constexpr uint8_t kStateFour = 4, kStateSix = 6, kStateSeven = 7, kStateEight = 8;
constexpr int8_t kStateAfterHold = 3;
constexpr int16_t kStateFourWindow = 20, kStateSevenWindow = 90;
constexpr float kDefaultHeight = 1.3f;                      // 0x3FA66666
constexpr float kStateEightHeight = 0x1.d47ae0p+0f;         // 1.83 (0x3FEA3D70)
constexpr float kStateEightSwitch = 0.44f;                  // 0x3EE147AE
constexpr float kNearOffset = 1.0f, kFarOffset = 20.0f;
constexpr float kFollowRate = 0.5f;
constexpr float kStepLimit = 1e-6f;                         // 0x358637BD

}  // namespace

// player_follow_state_step @0C0789CC: one step of the follow state. `value` is stored to +120 (and +124); `holdTime`, `byte95`
// and `byte102` arm the hold.
//  * Hold not running (+92 != 1): stores both floats, sets +93 and the hold time, clears +95 and, on the followed
//    player's side, sets the near (+-1) and far (+-20) limits around its float +1144 (the negative side when that
//    float is not positive).
//  * Hold running: stores +120, clears +94 and counts the hold down; when it reaches zero +124 is stored too (not
//    for states 4 and 6 on the positive side), +93 is cleared in state 4 on the negative side, the state becomes 3,
//    the hold ends and +95 / +102 take the given bytes.
// Then the target is (followed +1136, 1.3, followed +1144), except: in state 4 on the positive side within the first
// 20 ticks of the hold, x comes from the world object; in state 8 the height is 1.83 and, when |+1144| > 0.44, the
// target is (followed +1148, followed +1156); in state 7 with the hold running and under 90 ticks, x and z are the
// world object's. Unless +94 is set the position is set to it; then the camera follows at 0.5, the step toward the
// target runs and player_update_movement finishes the step.
void follow_state_step(uint32_t self, float value, uint32_t holdTime, uint32_t byte95, uint32_t byte102,
                       ContextPointer context) {
    // Three saved registers, fr13..fr15, pr and 12 bytes of locals.
    {
        const GuestFrame frame(40);
        const uint8_t state = static_cast<uint8_t>(load<int8_t>(self + kState));
        const uint32_t control = load<uint32_t>(load<uint32_t>(context.address + kContextControl));
        const uint32_t followedIndex = load<uint32_t>(control + kControlFollowed);
        const uint32_t followed = load<uint32_t>(context.address + kContextPlayers + 4 * followedIndex);
        const float side = load<float>(followed + kFollowedB);
        const uint8_t negativeSide = side > 0.0f ? 0 : 1;
        float targetZ = side;
        float targetX = load<float>(followed + kFollowedA);
        float targetY = kDefaultHeight;

        if (load<uint8_t>(self + kHoldActive) != 1) {
            store<float>(self + kFloat124, value);
            store<float>(self + kFloat120, value);
            store<uint8_t>(self + kByte93, 1);
            store<uint8_t>(self + kByte95, 0);
            store<uint16_t>(self + kHoldTime, static_cast<uint16_t>(holdTime));
            if (negativeSide == 1) {
                store<float>(self + kLimitNearNegative, load<float>(followed + kFollowedB) + -kNearOffset);
                store<float>(self + kLimitFarNegative, load<float>(followed + kFollowedB) + -kFarOffset);
            } else {
                store<float>(self + kLimitNearPositive, load<float>(followed + kFollowedB) + kNearOffset);
                store<float>(self + kLimitFarPositive, load<float>(followed + kFollowedB) + kFarOffset);
            }
        } else {
            store<float>(self + kFloat120, value);
            store<uint8_t>(self + kTargetHeld, 0);
            const int16_t remaining = static_cast<int16_t>(load<int16_t>(self + kHoldTime) - 1);
            store<int16_t>(self + kHoldTime, remaining);
            if (remaining == 0) {
                if (state == kStateFour && negativeSide == 1) store<uint8_t>(self + kByte93, 0);
                if (negativeSide != 0 || (state != kStateFour && state != kStateSix)) {
                    store<float>(self + kFloat124, value);
                }
                store<int8_t>(self + kState, kStateAfterHold);
                store<uint8_t>(self + kHoldActive, 0);
                store<uint8_t>(self + kByte102, static_cast<uint8_t>(byte102));
                store<uint8_t>(self + kByte95, static_cast<uint8_t>(byte95));
            }
        }

        if (state == kStateFour) {
            if (negativeSide == 0 && load<int16_t>(self + kHoldTime) < kStateFourWindow) {
                targetX = load<float>(load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject) +
                                      kObjectX);
            }
        } else if (state == kStateEight) {
            if (std::fabs(targetZ) > kStateEightSwitch) {
                targetX = load<float>(followed + kFollowedC);
                targetZ = load<float>(followed + kFollowedD);
            }
            targetY = kStateEightHeight;
        } else if (state == kStateSeven) {
            if (load<uint8_t>(self + kHoldActive) == 1 && load<int16_t>(self + kHoldTime) < kStateSevenWindow) {
                const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject);
                targetX = load<float>(object + kObjectX);
                targetZ = load<float>(object + kObjectZ);
            }
        }

        if (load<int8_t>(self + kTargetHeld) == 0) call_game<void>(kSetPosition, self, targetX, targetY, targetZ);
        call_game<void>(kSmoothFollow, self, kFollowRate);
        call_game<void>(kStepTowardTarget, self, kStepLimit);
    }
    tail_call_game<void>(kUpdateMovement, self);
}

// player_follow_target_step @0C0789A0: the camera classifies the player's target, follows it at half rate, the player
// steps toward its target by at most `limit` and the usual movement update finishes. The limit is kept in a stack slot
// of the original's frame (two saved words and one local).
void follow_target_step(uint32_t self, float limit) {
    {
        const GuestFrame frame(12);
        store<float>(frame[0], limit);
        call_game<void>(kClassifyTarget, self);
        call_game<void>(kSmoothFollow, self, kFollowRate);
        call_game<void>(kStepTowardTarget, self, load<float>(frame[0]));
    }
    tail_call_game<void>(kUpdateMovement, self);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0789CC, player_follow_state_step, game::player::follow_state_step)
VS2_GAME_FUNCTION(0x0C0789A0, player_follow_target_step, game::player::follow_target_step)
