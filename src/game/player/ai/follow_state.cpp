// The per-frame state update of an AI "follow" record: it pairs an actor with the player being followed, measures
// the angle and distance between them and sets the record's mode byte (+14: 0 off, 1 follow, 2 close follow).
// The context (r14) is a ContextPointer whose first word is the game's angle routine (dx, dz -> 16-bit angle).
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInSideRectangle = 0x0C0A206C;   // player_in_side_rectangle(x, z): non-zero when inside

constexpr uint32_t kContextBoundary = 16;   // word: record whose floats +68 and +72 veto the angle test when positive

// Fields of the follow record.
constexpr uint32_t kFollowActor = 0;        // word: the actor's player record
constexpr uint32_t kFollowTarget = 4;       // word: the followed player's record
constexpr uint32_t kFollowKind = 8;         // byte; 6 keeps the recorded side flag
constexpr uint32_t kFollowFlag = 12;        // byte
constexpr uint32_t kFollowMode = 14;        // byte: 0 off, 1 follow, 2 close follow
constexpr uint32_t kFollowClear = 16;       // byte

// Fields of a player record.
constexpr uint32_t kPlayerX = 1136;
constexpr uint32_t kPlayerZ = 1144;
constexpr uint32_t kTargetX = 524;          // float: where the followed player is heading
constexpr uint32_t kTargetZ = 528;          // float
constexpr uint32_t kTargetAngle = 540;      // word: angle from the followed player's goal toward the actor
constexpr uint32_t kTargetDistance = 544;   // float: distance from the followed player's goal to the actor
constexpr uint32_t kTargetTurnA = 132;      // s16
constexpr uint32_t kTargetTurnB = 204;      // s16
constexpr uint32_t kTargetSpeed = 148;      // float

// |difference| of two 16-bit angles as the game computes it (sign-extended, negated, truncated to 16 bits).
uint32_t angle_gap(int32_t from, int32_t to) {
    const int32_t difference = static_cast<int16_t>(to - from);
    const int32_t magnitude = difference >= 0 ? difference : -difference;
    return static_cast<uint16_t>(magnitude);
}

}  // namespace

// ai_update_follow @0C0A0EE4: updates the follow record `follow` (see the file comment). Returns 6 when the record's
// flag is set and its kind is 6, otherwise 16 (the value the original leaves in its result register after clearing
// byte +16).
int32_t update_follow(uint32_t follow, ContextPointer context) {
    constexpr float kCoincident = 0x1.ad7f28p-24f;  // game value 9.99999994e-08: squared distances below it count as 0
    constexpr float kRangeScale = 0x1.8a6b4ep+1f;   // 3.0814 (0x404535A7): reach of the follow zone
    constexpr float kNearDistance = 0x1.8a6b4ep+2f; // 6.1628 (0x40C535A7)
    constexpr float kEdge = 0x1.a40000p+5f;         // 52.5
    constexpr float kCloseSpeed = 0x1.c00000p+3f;   // 14
    constexpr float kOpenSpeed = 0x1.a00000p+3f;    // 13 (0x41500000)
    constexpr int32_t kWideTurn = 24575;
    constexpr int32_t kNarrowTurn = 8191;
    constexpr uint8_t kKindKeep = 6;
    constexpr uint32_t kBoundaryA = 68, kBoundaryB = 72;

    GuestFrame frame(44);  // six saved registers, fr15, the return address and three local words
    const uint32_t actor = load<uint32_t>(follow + kFollowActor);
    const uint32_t target = load<uint32_t>(follow + kFollowTarget);
    const uint32_t angle_routine = load<uint32_t>(context.address);
    bool turning = false;  // the angle between the goal and the actor is more than a quarter turn off

    // Angle from the actor to the followed player's goal, stored for later frames.
    const float to_z = load<float>(target + kTargetZ) - load<float>(actor + kPlayerZ);
    const float to_x = load<float>(target + kTargetX) - load<float>(actor + kPlayerX);
    const uint32_t angle = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angle_routine, to_x, to_z)));
    store<uint32_t>(target + kTargetAngle, angle);

    const float dx = load<float>(actor + kPlayerX) - load<float>(target + kTargetX);
    const float dz = load<float>(actor + kPlayerZ) - load<float>(target + kTargetZ);
    const float squared = dx * dx + dz * dz;
    store<float>(target + kTargetDistance, kCoincident > squared ? 0.0f : std::sqrt(squared));
    bool away = load<float>(target + kTargetDistance) > kRangeScale;  // outside the follow zone

    if (away) {
        const int32_t goal_angle = static_cast<int16_t>(load<uint32_t>(target + kTargetAngle));
        if (angle_gap(load<int16_t>(target + kTargetTurnB), goal_angle) > static_cast<uint32_t>(kWideTurn)) {
            const uint32_t boundary = load<uint32_t>(context.address + kContextBoundary);
            if (load<float>(boundary + kBoundaryA) > 0.0f || load<float>(boundary + kBoundaryB) > 0.0f) {
                away = false;
            } else if (kNearDistance > load<float>(target + kTargetDistance)) {
                if (load<int8_t>(follow + kFollowFlag) == 0 ||
                    angle_gap(load<int16_t>(target + kTargetTurnA), load<int16_t>(target + kTargetTurnB)) <
                        static_cast<uint32_t>(kNarrowTurn)) {
                    away = false;
                }
            }
            turning = true;
        }
    }
    if (away) {
        const uint32_t heading = load<uint32_t>(target + kTargetAngle) & 0xFFFF;
        const float offset = math::fsca_sin_cos(heading).sin * kRangeScale;
        if (std::fabs(load<float>(actor + kPlayerX) + offset) > kEdge) away = false;
    }

    if (away || (call_game<uint32_t>(kInSideRectangle, load<float>(actor + kPlayerX),
                                     load<float>(actor + kPlayerZ)) & 0xFF) == 0) {
        store<int8_t>(follow + kFollowMode, 0);
    } else if (turning) {
        store<int8_t>(follow + kFollowMode, 1);
    } else {
        if (load<int8_t>(follow + kFollowMode) == 0) store<int8_t>(follow + kFollowMode, 1);
        if (load<uint8_t>(follow + kFollowMode) == 2) {
            if (load<float>(target + kTargetSpeed) > kCloseSpeed) store<int8_t>(follow + kFollowMode, 1);
        } else if (kOpenSpeed > load<float>(target + kTargetSpeed)) {
            store<int8_t>(follow + kFollowMode, 2);
        }
    }

    if (load<int8_t>(follow + kFollowFlag) != 0 && load<uint8_t>(follow + kFollowKind) == kKindKeep) return kKindKeep;
    store<int8_t>(follow + kFollowClear, 0);
    return 16;
}


// ai_finish_follow @0C0A1D0E: ends a follow: the followed player `target` is sent to a point 0.7 units behind the
// goal (+160, +168 of the record) along the direction the actor faces, the actor's mode is cleared and the target's
// distance (+544) and its state word (+264 = 25) are set. The direction is the angle from the actor to the goal
// when the goal's x is under 1.0 in magnitude or the goal is more than 0.7 from the actor; otherwise it is the
// side's stored angle.
int32_t finish_follow(uint32_t follow, ContextPointer context) {
    constexpr uint32_t kGoalX = 160, kGoalZ = 168;
    constexpr uint32_t kContextSides = 76;
    constexpr uint32_t kSideStoredAngle = 88;
    constexpr uint32_t kPlayerSlot = 14;
    constexpr uint32_t kTargetPosition = 0x0C0C869C;   // player_set_target_pos(player, mode, code, x, z)
    constexpr uint32_t kTargetDistance = 544, kTargetState = 264;
    constexpr uint32_t kMode = 4;
    constexpr uint32_t kStateFinished = 25;
    constexpr float kOne = 1.0f;
    constexpr float kNearSquared = 0x1.f5c28ep-2f;     // 0.49 (0x3EFAE147)
    constexpr float kBehind = -0x1.666666p-1f;         // -0.7 (0xBF333333)
    constexpr float kCoincident = 0x1.ad7f28p-24f;     // game value 9.99999994e-08

    GuestFrame frame(36);  // three saved registers, three saved floats, the return address and two local words
    const uint32_t actor = load<uint32_t>(follow + 0);
    const uint32_t target = load<uint32_t>(follow + 4);
    const uint32_t angle_routine = load<uint32_t>(context.address);
    const auto side_angle = [&]() {
        const int32_t slot = load<int8_t>(actor + kPlayerSlot);
        const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * static_cast<uint32_t>(slot));
        return load<uint32_t>(side + kSideStoredAngle);
    };

    bool use_routine = kOne > std::fabs(load<float>(follow + kGoalX));
    if (!use_routine) {
        const float dx = load<float>(follow + kGoalX) - load<float>(actor + kPlayerX);
        const float dz = load<float>(follow + kGoalZ) - load<float>(actor + kPlayerZ);
        use_routine = dx * dx + dz * dz > kNearSquared;
    }
    uint32_t angle;
    if (use_routine) {
        const float dz = load<float>(follow + kGoalZ) - load<float>(actor + kPlayerZ);
        const float dx = load<float>(follow + kGoalX) - load<float>(actor + kPlayerX);
        angle = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angle_routine, dx, dz)));
    } else {
        angle = side_angle();
    }
    const math::SineCosine direction = math::fsca_sin_cos(angle);
    const float behind_x = load<float>(follow + kGoalX) + direction.sin * kBehind;
    const float behind_z = load<float>(follow + kGoalZ) + direction.cos * kBehind;
    call_game<void>(kTargetPosition, target, kMode, side_angle(), behind_x, behind_z);

    const float dx = load<float>(actor + kPlayerX) - behind_x;
    const float dz = load<float>(actor + kPlayerZ) - behind_z;
    const float squared = dx * dx + dz * dz;
    store<float>(target + kTargetDistance, kCoincident > squared ? 0.0f : std::sqrt(squared));
    store<uint32_t>(target + kTargetState, kStateFinished);
    store<int8_t>(follow + kFollowMode, 0);
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A0EE4, ai_update_follow, game::player::update_follow)
VS2_GAME_FUNCTION(0x0C0A1D0E, ai_finish_follow, game::player::finish_follow)
