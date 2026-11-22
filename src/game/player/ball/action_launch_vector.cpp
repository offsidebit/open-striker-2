// The launch vector of a generic ball action: how fast, in which direction and with which coefficients the action
// record sends the ball, from the ball's velocity, the player's state and the head of the event queue.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kQueueHeadValue = 0x0C07124C;   // match_queue_a_head_value2(world) -> float
constexpr uint32_t kReadAngleSigned = 0x0C10996E;  // math_read_angle_signed(x, z) -> angle folded to +-90 degrees

// Fields of the match context (r14).
constexpr uint32_t kContextWorld = 4;              // word: world block
constexpr uint32_t kWorldBall = 14488;             // word: the ball record
constexpr uint32_t kBallVelocityX = 24, kBallVelocityZ = 20;    // floats
constexpr uint32_t kBallQueueIndex = 6;            // s16

// Fields of the player record.
constexpr uint32_t kPlayerRecord = 3328;           // word: record with the player's state
constexpr uint32_t kRecordPose = 628;              // word: pose record with a word at +84 and a flag byte at +25
constexpr uint32_t kRecordHeading = 660;           // s16
constexpr uint32_t kRecordTarget = 680;            // s16
constexpr uint32_t kPoseWord = 84, kPoseFlags = 25;

// Fields of the action record this fills.
constexpr uint32_t kActionSpeed = 140;             // float
constexpr uint32_t kActionAngle = 144;             // word
constexpr uint32_t kActionTurn = 148;              // word
constexpr uint32_t kActionLift = 152;              // float
constexpr uint32_t kActionSide = 156;              // float

constexpr float kTinySquared = 0x1.ad7f28p-24f;    // game value 9.9999994e-08 (0x33D6BF94)
constexpr float kNearLimit = 0x1.01c71ap+4f;       // game value 16.111109 (0x4180E38D)
constexpr float kMidLimit = 0x1.4d5554p+4f;        // game value 20.833332 (0x41A6AAAA)
constexpr float kFalloffLimit = 0x1.e8e38cp+3f;    // game value 15.277777 (0x417471C6)
constexpr float kScaleNear = 0x1.999998p-4f;       // game value 0.099999994 (0x3DCCCCCC)
constexpr float kScaleMid = 0x1.999998p-3f;        // game value 0.19999999 (0x3E4CCCCC)
constexpr float kScaleFar = 0x1.333332p-2f;        // game value 0.29999998 (0x3E999999)
constexpr float kFalloffDistance = 55.0f;
constexpr float kFalloffSlope = 0x1.1c71c6p-2f;    // game value 0.27777776 (0x3E8E38E3)
constexpr float kQuarterTurn = 16384.0f;
constexpr float kHalfTurn = 32768.0f;
constexpr float kBiasWeight = 0x1.eb851ep-2f;      // game value 0.48 (0x3EF5C28F)
constexpr float kBiasOffset = -0.5f;
constexpr float kLateralWeight = 0x1.999998p-2f;   // game value 0.39999998 (0x3ECCCCCC)
constexpr float kFalloffWeight = 0.5f;
constexpr float kLateralOffset = 0x1.ccccccp-2f;   // game value 0.45 (0x3EE66666)
constexpr float kTurnStep = 1024.0f;
constexpr float kSideSlow = 0x1.999998p-3f;        // game value 0.19999999 (0x3E4CCCCC)
constexpr float kSideFast = 0x1.999998p-1f;        // game value 0.79999995 (0x3F4CCCCC)
constexpr float kMinimumSpeed = 0x1.79c71ap+3f;    // game value 11.805554 (0x413CE38D)

}  // namespace

// ball_action_set_launch_vector @0C0B1FB0: fills the launch fields of `action` (+140 speed, +144 angle, +148 turn, +152 lift, +156
// side) for `player`. The ball's velocity (x, z) gives a base speed and, through the folded angle, a factor that
// shrinks with the angle; the speed band (three scales by the base speed) and a falloff for a base speed under 15.3
// mix with the pose word at +84 of the player's pose record into the x and z components, whose length is the speed
// (at least 11.8) and whose angle is stored. The turn is the event queue's value reduced by 1024 in the direction
// of the player's target; lift and side depend on the pose flag and the falloff.
void ball_action_set_launch_vector(uint32_t action, uint32_t player, ContextPointer context) {
    SavedCalleeSavedFloats saved_floats;  // the original keeps fr12..fr15 as locals and restores them on return
    GuestFrame frame(40);                 // 3 registers, 4 floats, pr and 8 bytes of locals
    const uint32_t record = load<uint32_t>(player + kPlayerRecord);
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[0], world);
    const float velocity_x = load<float>(load<uint32_t>(world + kWorldBall) + kBallVelocityX);
    const float velocity_z = load<float>(load<uint32_t>(world + kWorldBall) + kBallVelocityZ);

    const float base_squared = velocity_x * velocity_x + velocity_z * velocity_z;
    float base_speed = kTinySquared > base_squared ? 0.0f : std::sqrt(base_squared);
    const int32_t ball_angle = call_game<int32_t>(kReadAngleSigned, velocity_x, velocity_z);
    store<uint32_t>(frame[4], static_cast<uint32_t>(ball_angle));

    const uint32_t world_again = load<uint32_t>(context.address + kContextWorld);
    int32_t turn = load<int16_t>(load<uint32_t>(world_again + kWorldBall) + kBallQueueIndex);
    float lift = call_game<float>(kQueueHeadValue, world_again);
    const int32_t angle_word = static_cast<int32_t>(load<uint32_t>(frame[4]));
    const float angle_ratio = std::fabs(static_cast<float>(angle_word)) / kQuarterTurn;
    const float angle_factor = -angle_ratio + 1.0f;
    const uint32_t pose = load<uint32_t>(record + kRecordPose);
    const float pose_ratio = std::fabs(static_cast<float>(static_cast<int32_t>(load<uint32_t>(pose + kPoseWord)))) /
                             kHalfTurn;

    float band;
    if (kNearLimit > base_speed) band = kScaleNear;
    else if (kMidLimit > base_speed) band = kScaleMid;
    else band = kScaleFar;
    float scaled_pose = pose_ratio * band;
    float falloff;
    if (kFalloffLimit > base_speed) {
        base_speed = base_speed / kFalloffDistance;
        base_speed = base_speed * kFalloffSlope;
        falloff = 1.0f - base_speed;
    } else {
        falloff = 0.0f;
    }
    scaled_pose = scaled_pose - angle_factor * kBiasWeight;
    const float falloff_half = falloff * kFalloffWeight;
    scaled_pose = scaled_pose + kBiasOffset;
    const float lateral = (kLateralWeight * angle_factor + falloff_half) + kLateralOffset;
    const float launch_x = scaled_pose * velocity_x;      // the original multiplies by the component read at +24
    const float launch_z = lateral * velocity_z;          // and by the one read at +20

    const int16_t heading = load<int16_t>(record + kRecordHeading);
    const int16_t target = load<int16_t>(record + kRecordTarget);
    const float direction = static_cast<int16_t>(target - heading) >= 0 ? 1.0f : -1.0f;
    const uint32_t pose_again = load<uint32_t>(record + kRecordPose);
    const int32_t step = static_cast<int32_t>(op_ftrc(direction * kTurnStep));
    turn -= step;
    float side;
    if ((load<int8_t>(pose_again + kPoseFlags) & 1) != 1 || falloff > 0.0f) {
        side = direction * kSideSlow;
        lift = -1.0f;
    } else {
        side = direction * kSideFast;
        lift = lift - 1.0f;
    }
    store<uint32_t>(action + kActionTurn, static_cast<uint32_t>(turn));
    const int32_t launch_angle = call_game<int32_t>(kReadAngleSigned, launch_x, launch_z);
    const float launch_squared = launch_x * launch_x + launch_z * launch_z;
    store<uint32_t>(action + kActionAngle, static_cast<uint32_t>(launch_angle));
    const float speed = kTinySquared > launch_squared ? 0.0f : std::sqrt(launch_squared);
    store<float>(action + kActionSpeed, speed);
    if (kMinimumSpeed > load<float>(action + kActionSpeed)) store<float>(action + kActionSpeed, kMinimumSpeed);
    store<float>(action + kActionSide, side);
    store<float>(action + kActionLift, lift);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B1FB0, ball_action_set_launch_vector, game::player::ball_action_set_launch_vector)
