// AI "clear" action: a player that is in motion near its own end looks for a team-mate inside a cone pointing up
// or across the pitch; when one is found it commits to a clearance towards it, otherwise it tries the generic
// apply step with phase 3 or 4 (by the side of the pitch it is on).
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepPhase = 0x00;      // byte: 3 or 4 once the clearance is chosen
constexpr uint32_t kStepMode = 0x01;       // byte: 0, 1 or other, picks the base reach
constexpr uint32_t kStepTimer = 0x02;      // byte: set to -2
constexpr uint32_t kStepHeading = 28;      // word: heading of the clearance

// Player record.
constexpr uint32_t kPlayerSlot = 14;       // signed byte: slot index (0 is the first slot)
constexpr uint32_t kPlayerX = 1136;        // float
constexpr uint32_t kPlayerZ = 1144;        // float
constexpr uint32_t kContextWorld = 4;      // in the context: world record
constexpr uint32_t kContextSlots = 76;     // in the context: slot records by slot index
constexpr uint32_t kWorldMatch = 14488;    // word of the world record: match record
constexpr uint32_t kWorldMatchFlag = 14680; // signed byte of the world record: 1 disables the action
constexpr uint32_t kMatchBallX = 16;       // float of the match record
constexpr uint32_t kSlotReachScale = 72;   // float of a slot record
constexpr uint32_t kSlotKindForward = 60;  // signed byte of a slot record: kind beyond the reach
constexpr uint32_t kSlotKindBackward = 61; // signed byte of a slot record: kind within it
constexpr int8_t kKindBlocked = 3;

constexpr uint32_t kMotionFlag = 0x0C07EB04;    // player_check_motion_flag(player)
constexpr uint32_t kNearestInCone = 0x0C0E4D5C; // team_nearest_in_cone(asker, slot, heading, near, far, offset)
constexpr uint32_t kTargetAhead = 0x0C07F7EA;   // ai_target_ahead_of_ball(step, player, target)
constexpr uint32_t kApply = 0x0C07DD00;         // ai_fill_lane_action_record(step, player, phase, flag)

}  // namespace

// ai_target_ahead_of_ball: whether the target (word at `target`) lies on the far side of the ball in z: the threshold is
// +1.8925 or -1.8925 depending on which side of 0 and of +-24.965 the match record's x lies. The first two
// arguments are not read.
int32_t target_ahead_of_ball(uint32_t /*step*/, uint32_t /*player*/, uint32_t target, ContextPointer context) {
    constexpr float kOffsetZ = 0x1.e47ae0p+0f;   // game value 1.89249992 (0x3FF23D70)
    constexpr float kFarX = 0x1.8f70a2p+4f;      // game value 24.9649982 (0x41C7B851)
    const uint32_t record = load<uint32_t>(target);
    auto ball_x = [&] {
        return load<float>(load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMatch) +
                           kMatchBallX);
    };
    const float z = load<float>(record + kPlayerZ);
    if (ball_x() > 0.0f) {
        if (ball_x() > kFarX) return z > kOffsetZ ? 1 : 0;
        return z > -kOffsetZ ? 1 : 0;
    }
    if (!(ball_x() > -kFarX)) return z > -kOffsetZ ? 0 : 1;
    return z > kOffsetZ ? 0 : 1;
}

// ai_setup_clear_action: see the file comment. The cone's heading depends on the slot (the first slot aims along the
// pitch, the others across it) and the side of z; its reach grows with the mode's base distance plus a third of the
// distance to the end; the near limit is the median-style pick of 10, |z| + 20.1 and |z| - 9.1. Returns 1 when an
// action was set up.
int32_t clear_action(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr uint32_t kHeadingFirstNeg = 63715, kHeadingFirstPos = 34588;
    constexpr uint32_t kHeadingOtherNeg = 1820, kHeadingOtherPos = 30947;
    constexpr float kTen = 10.0f;
    constexpr float kBaseMode0 = 0x1.38df3ap+5f;   // game value 39.1089973 (0x421C6F9D)
    constexpr float kBaseMode1 = 0x1.21ea7ep+5f;   // game value 36.2394981 (0x4210F53F)
    constexpr float kBaseOther = 0x1.0af5c2p+5f;   // game value 33.3699989 (0x42057AE1)
    constexpr float kEndZ = 34.0f;
    constexpr float kMaxDepth = 0x1.bcccd0p+3f;    // game value 13.9000015 (0x415E6668)
    constexpr float kDepthDivisor = 3.0f;
    constexpr float kFarBias = 0x1.419998p+4f;     // game value 20.0999985 (0x41A0CCCC)
    constexpr float kNearBias = -0x1.233332p+3f;   // game value -9.09999943 (0xC1119999)
    constexpr float kCentreX = -0x1.0af5c2p+5f;    // game value -33.3699989 (0xC2057AE1)
    constexpr float kOffsetDivisor = 0x1.32147cp+4f;  // game value 19.1300011 (0x41990A3E)

    const uint32_t ctx = context.address;
    const int8_t slotIndex = load<int8_t>(player + kPlayerSlot);
    const uint32_t slot = load<uint32_t>(ctx + kContextSlots + 4 * slotIndex);
    const bool negativeZ = 0.0f > load<float>(player + kPlayerZ);
    const uint32_t heading = slotIndex == 0 ? (negativeZ ? kHeadingFirstNeg : kHeadingFirstPos)
                                            : (negativeZ ? kHeadingOtherNeg : kHeadingOtherPos);
    if (load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldMatchFlag) == 1) return 0;

    GuestFrame frame(28);  // six saved registers (two floats) and the return address
    if (call_game<int32_t>(kMotionFlag, player) == 0) return 0;

    const uint8_t mode = load<uint8_t>(step + kStepMode);
    const float base = mode == 0 ? kBaseMode0 : mode == 1 ? kBaseMode1 : kBaseOther;
    auto depth_left = [&] { return -std::fabs(load<float>(player + kPlayerZ)) + kEndZ; };
    float depth;
    if (0.0f > depth_left()) {
        depth = 0.0f;
    } else if (depth_left() > kMaxDepth) {
        depth = kMaxDepth;
    } else {
        depth = depth_left();
    }
    depth = depth / kDepthDivisor;
    const float reach = load<float>(slot + kSlotReachScale) * (base + depth);
    const int8_t kind = load<float>(player + kPlayerX) > reach ? load<int8_t>(slot + kSlotKindForward)
                                                               : load<int8_t>(slot + kSlotKindBackward);
    if (kind == kKindBlocked) return 0;

    auto near_term = [&] { return std::fabs(load<float>(player + kPlayerZ)) + kNearBias; };
    const float far = std::fabs(load<float>(player + kPlayerZ)) + kFarBias;
    float nearLimit;
    if (!(kTen > far)) {
        if (kTen > near_term()) {
            nearLimit = kTen;
        } else if (near_term() > far) {
            nearLimit = far;
        } else {
            nearLimit = near_term();
        }
    } else if (far > near_term()) {
        nearLimit = far;
    } else if (near_term() > kTen) {
        nearLimit = kTen;
    } else {
        nearLimit = near_term();
    }
    const float across = std::fabs((std::fabs(load<float>(player + kPlayerX)) + kCentreX) / kOffsetDivisor);
    const float offset = kTen * across + 1.0f;

    const uint32_t target = call_game<uint32_t>(kNearestInCone, player, int32_t{load<int8_t>(player + kPlayerSlot)},
                                                heading, nearLimit, far, offset);
    if (target != 0) {
        const bool ahead = call_game<int32_t>(kTargetAhead, step, player, target) != 0;
        store<uint8_t>(step + kStepPhase, ahead ? 3 : 4);
        store<uint32_t>(step + kStepHeading, heading);
        store<int8_t>(step + kStepTimer, -2);
        return 1;
    }
    const int32_t phase = load<float>(player + kPlayerZ) > 0.0f ? 3 : 4;
    return call_game<int32_t>(kApply, step, player, phase, 0) != 0 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07D3C0, ai_setup_clear_action, game::player::clear_action)
VS2_GAME_FUNCTION(0x0C07F7EA, ai_target_ahead_of_ball, game::player::target_ahead_of_ball)
