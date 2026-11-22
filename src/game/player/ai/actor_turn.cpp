// One step of an AI actor (dispatched for one action kind from the actor's per-mode switch at 0C09D0F2). The actor
// record holds its player (+0), the player's movement record (+4), a mode byte (+11) and a latch (+14). While the
// mode is active (not 0 or 7) the movement record is sent to the point the context keeps at [+20] + 88, its heading
// stepped toward the side's base heading turned by an eighth of a turn - left or right by the direction from the
// player to the point (+-34, 0) picked by the ball owner's z - and the mode becomes 7. Then the actor's slot is
// reset (sub_0c09cb96) under conditions on the movement record and the match side. The context (r14) is the match
// context. What the step stands for in the game is not established.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStepTowardMasked = 0x0C05AB7C;   // s16_step_toward_masked(current, target, max step)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;       // player_set_target_pos(record, mode, heading, x, z)
constexpr uint32_t kUpdateAirborne = 0x0C09CEC8;     // player_update_airborne_flags(actor)
constexpr uint32_t kActionCodeGe71 = 0x0C09CB84;     // player_target_action_code_ge_71(actor) -> non-zero
constexpr uint32_t kSetSlot = 0x0C09CB96;            // player_set_action_slot(actor, slot)

constexpr uint32_t kContextAngle = 0;                // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;                // word: world record
constexpr uint32_t kContextMatch = 8;                // word: match record
constexpr uint32_t kContextPoint = 20;               // word: record whose floats +88/+92 are the target point
constexpr uint32_t kContextControls = 76;            // control record per side index; word +88 a base heading
constexpr uint32_t kContextPlayers = 196;            // player record per player index
constexpr uint32_t kWorldOwnerIndex = 14504;         // world: word, the ball owner's player index
constexpr uint32_t kMatchSide = 204;                 // match: word, a side number
constexpr uint32_t kPointX = 88, kPointZ = 92;
constexpr uint32_t kControlHeading = 88;

constexpr uint32_t kActorPlayer = 0, kActorMovement = 4;
constexpr uint32_t kActorMode = 11;                  // u8: 0 and 7 skip the turn
constexpr uint32_t kActorLatch = 14;                 // byte, cleared by the turn

constexpr uint32_t kPlayerSideNumber = 12;           // s8
constexpr uint32_t kPlayerSide = 14;                 // s8: control index
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr uint32_t kMoveHeading = 132;               // movement: word, current heading
constexpr uint32_t kMoveSpeedGate = 148;             // movement: float
constexpr uint32_t kMoveTimer = 264;                 // movement: word, set to 25
constexpr uint32_t kMoveDistance = 544;              // movement: float, distance to the point
constexpr uint32_t kMoveFlag556 = 556;               // movement: s8
constexpr uint32_t kMoveTarget = 632;                // movement: word, record whose u8 +24 is a mode
constexpr uint32_t kMoveFlag836 = 836;               // movement: u8
constexpr uint32_t kMoveState = 964;                 // movement: u8, set to 7 on exit

constexpr uint8_t kModeIdle = 0, kModeDone = 7;
constexpr float kCentreBand = 0x1.233332p+2f;        // 4.54999971 (0x40919999)
constexpr float kPointOffsetX = 34.0f;
constexpr float kSpeedGate = 0x1.473EAAp+2f;         // 5.11319971 (0x40A39F55)
constexpr float kMinSquare = 0x1.AD7F28p-24f;        // 9.99999941e-08 (0x33D6BF94)
constexpr uint32_t kEighthTurn = 8191;
constexpr uint32_t kSlowStep = 2047;
constexpr uint32_t kMoveTimerValue = 25;
constexpr uint32_t kTargetMode = 4;
constexpr uint32_t kSlotDone = 7, kSlotIdle = 0;

void turn_and_move(uint32_t ctx, uint32_t actor, uint32_t player, uint32_t movement) {
    const uint32_t pointRecord = load<uint32_t>(ctx + kContextPoint);
    const float pointZ = load<float>(pointRecord + kPointZ);
    const float pointX = load<float>(pointRecord + kPointX);

    const uint32_t ownerIndex = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwnerIndex);
    const uint32_t owner = load<uint32_t>(ctx + kContextPlayers + 4 * ownerIndex);
    int32_t sign = 0.0f > load<float>(owner + kPlayerZ) ? 1 : -1;
    if (kCentreBand > std::fabs(load<float>(owner + kPlayerZ))) sign = 0;

    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
    uint32_t heading = load<uint32_t>(control + kControlHeading);
    const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
    const float dz = -load<float>(player + kPlayerZ) + 0.0f;
    const float dx = static_cast<float>(sign) * kPointOffsetX - load<float>(player + kPlayerX);
    const int16_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
    const int16_t turn = static_cast<int16_t>(static_cast<uint32_t>(static_cast<uint16_t>(angle)) - heading);
    heading = turn > 0 ? heading + kEighthTurn : heading - kEighthTurn;
    store<uint8_t>(actor + kActorMode, kModeDone);

    uint32_t maxStep = kSlowStep;
    if (load<uint8_t>(movement + kMoveFlag836) == 1 &&
        load<uint8_t>(load<uint32_t>(movement + kMoveTarget) + 24) == 1) {
        maxStep = kEighthTurn;
    }
    const uint32_t stepped =
        call_game<uint32_t>(kStepTowardMasked, load<uint32_t>(movement + kMoveHeading), heading, maxStep);
    call_game<void>(kSetTargetPos, movement, kTargetMode, stepped, pointX, pointZ);

    const float toX = load<float>(player + kPlayerX) - pointX;
    const float toZ = load<float>(player + kPlayerZ) - pointZ;
    const float zz = toZ * toZ;
    const float square = toX * toX + zz;
    store<float>(movement + kMoveDistance, kMinSquare > square ? 0.0f : std::sqrt(square));
    store<uint32_t>(movement + kMoveTimer, kMoveTimerValue);
    store<uint8_t>(actor + kActorLatch, 0);
    call_game<void>(kUpdateAirborne, actor);
}

}  // namespace

// ai_actor_turn_step @0C09F104. After the turn: when the target's action code is below 71 and either the movement flag
// +556 is set or its float +148 is below 5.1132, the slot becomes 7; otherwise, when the match side differs from
// the player's, the slot becomes 0. The movement record's state byte +964 is 7 on exit.
void ai_actor_turn_step(uint32_t actor, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(36);   // six saved registers, two saved floats and the return address
    const uint8_t mode = load<uint8_t>(actor + kActorMode);
    const uint32_t player = load<uint32_t>(actor + kActorPlayer);
    const uint32_t movement = load<uint32_t>(actor + kActorMovement);
    if (mode != kModeIdle && mode != kModeDone) turn_and_move(ctx, actor, player, movement);

    bool done = false;
    if (call_game<int32_t>(kActionCodeGe71, actor) == 0) {
        done = load<int8_t>(movement + kMoveFlag556) != 0 || kSpeedGate > load<float>(movement + kMoveSpeedGate);
    }
    if (done) {
        call_game<void>(kSetSlot, actor, kSlotDone);
    } else {
        const int32_t side = load<int8_t>(player + kPlayerSideNumber);
        if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) != side) {
            call_game<void>(kSetSlot, actor, kSlotIdle);
        }
    }
    store<uint8_t>(movement + kMoveState, kModeDone);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09F104, ai_actor_turn_step, game::player::ai_actor_turn_step)
