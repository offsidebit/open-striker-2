// AI actor steps. The first guards the goal (by its constants: 3.66 is half the goal width, 51.2 the x of a goal
// line; the caller, the actor's per-mode dispatch at 0C09D0C6, picks it for one action kind). In modes 0 and 1 the
// actor covers a goal-line point, tries the two opposing control targets, or presses the ball owner by steering to a
// point on the line between the posts; modes 2 and 3 only re-target on a frame-counter cadence. The actor record's
// +0 is its player, +4 a second record whose byte +964 is set to 7 on every exit. The context (r14) is the match
// context.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBallAwayFromLines = 0x0C0A1F58;   // ai_ball_away_from_lines(actor) -> non-zero
constexpr uint32_t kCoverPointStep = 0x0C0A158A;      // ai_cover_point_step(actor)
constexpr uint32_t kTargetWinsRace = 0x0C0A2C86;      // ai_target_wins_race(actor, target, 1) -> 1: target first
constexpr uint32_t kMoveTowardTarget = 0x0C0A0C7C;    // ai_guard_step(actor, kind)
constexpr uint32_t kSetSlot = 0x0C09CB96;             // player_set_action_slot(actor, slot)
constexpr uint32_t kPressOwnerTarget = 0x0C0A3798;    // ai_press_owner_target(actor) -> owner player or 0
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;     // player_ai_pick_target_point(player)
constexpr uint32_t kSteerToPoint = 0x0C0A408E;        // ai_steer_to_point(actor, mode, heading, x, z)

constexpr uint32_t kContextAngle = 0;         // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextClock = 52;        // word: record whose word +44 is a frame counter
constexpr uint32_t kContextControls = 76;     // control record per side index; float +76 is the side's sign
constexpr uint32_t kContextPlayers = 196;     // player record per player index
constexpr uint32_t kClockFrames = 44;
constexpr uint32_t kControlOpponent = 776;    // control: word, a player index
constexpr uint32_t kControlSign = 76;         // control: float, +1 or -1 by the side's goal

constexpr uint32_t kActorPlayer = 0;          // word
constexpr uint32_t kActorRecord = 4;          // word
constexpr uint32_t kActorMode = 12;           // u8 / s8
constexpr uint32_t kActorLatch = 14;          // u8, cleared after a press
constexpr uint32_t kRecordState = 964;        // u8 of the +4 record, set to 7
constexpr uint8_t kRecordStateDone = 7;

constexpr uint32_t kPlayerSide = 14, kPlayerOtherSide = 15;   // s8: control indices
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;          // floats
constexpr uint32_t kPlayerAi = 3328;                          // word: the player's AI record
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;          // floats of the AI record

constexpr float kPointHalfWidth = 0x1.947AE0p+1f;   // 3.15999985 (0x404A3D70)
constexpr float kGoalHalfWidth = 0x1.D47AE0p+1f;    // 3.65999985 (0x406A3D70)
constexpr float kGoalLineX = 0x1.999998p+5f;        // 51.1999969 (0x424CCCCC)
constexpr float kNearLine = 1.5f;

constexpr uint32_t kCadenceMode2 = 0x3, kCadenceMode3 = 0x1F;
constexpr uint32_t kKindIdle = 0, kKindHold = 2, kKindBack = 3;
constexpr uint32_t kSlotGuard = 4, kSteerMode = 4;

uint32_t opponent_target(uint32_t ctx, uint32_t player, uint32_t sideField) {
    const int32_t side = load<int8_t>(player + sideField);
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
    const uint32_t index = load<uint32_t>(control + kControlOpponent);
    return load<uint32_t>(ctx + kContextPlayers + 4 * index);
}

// Steers the actor towards the press point for `owner`: x on the own goal line unless the player already stands
// within 1.5 of the line at +51.2, z the owner's own z when he is between the posts, else his AI point's z.
void press_owner(uint32_t ctx, uint32_t actor, uint32_t player, uint32_t owner) {
    const uint32_t ownerAi = load<uint32_t>(owner + kPlayerAi);
    call_game<void>(kPickTargetPoint, owner);
    const float pointX = load<float>(ownerAi + kAiPointX);
    const float pointZ = load<float>(ownerAi + kAiPointZ);
    if (!(kPointHalfWidth > std::fabs(pointZ)) && !(kGoalHalfWidth > std::fabs(load<float>(owner + kPlayerZ)))) {
        call_game<void>(kMoveTowardTarget, actor, kKindBack);
        return;
    }

    float x;
    if (kNearLine > std::fabs(load<float>(player + kPlayerX) + -kGoalLineX)) {
        x = load<float>(player + kPlayerX);
    } else {
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
        x = load<float>(control + kControlSign) * kGoalLineX;
    }
    const bool ownerBetweenPosts = kGoalHalfWidth > std::fabs(load<float>(owner + kPlayerZ));
    const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
    const float z = ownerBetweenPosts ? load<float>(owner + kPlayerZ) : pointZ;

    const float dz = pointZ - load<float>(player + kPlayerZ);
    const float dx = pointX - load<float>(player + kPlayerX);
    const int16_t heading = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
    call_game<void>(kSteerToPoint, actor, kSteerMode, static_cast<uint32_t>(static_cast<uint16_t>(heading)), x, z);
}

}  // namespace

// ai_goal_guard_step @0C09D5CE.
void ai_goal_guard_step(uint32_t actor, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Four saved registers, four saved floats, the return address and the +4 record kept as a local.
    GuestFrame frame(40);
    store<uint32_t>(frame[0], load<uint32_t>(actor + kActorRecord));
    const uint32_t player = load<uint32_t>(actor + kActorPlayer);

    const uint8_t mode = load<uint8_t>(actor + kActorMode);
    if (mode == 0 || mode == 1) {
        bool acted = false;
        bool press = false;
        if (load<int8_t>(actor + kActorMode) == 0 && call_game<int32_t>(kBallAwayFromLines, actor) != 0) {
            call_game<void>(kCoverPointStep, actor);
            acted = true;
            press = true;
        } else if (call_game<int32_t>(kTargetWinsRace, actor, opponent_target(ctx, player, kPlayerSide), 1) != 0 ||
                   call_game<int32_t>(kTargetWinsRace, actor, opponent_target(ctx, player, kPlayerOtherSide), 1) != 0) {
            press = true;
        } else {
            call_game<void>(kMoveTowardTarget, actor, kKindIdle);
            call_game<void>(kSetSlot, actor, kSlotGuard);
        }
        if (press) {
            const uint32_t owner = call_game<uint32_t>(kPressOwnerTarget, actor);
            if (owner != 0) {
                press_owner(ctx, actor, player, owner);
                store<uint8_t>(actor + kActorLatch, 0);
                acted = true;
            }
            if (!acted) call_game<void>(kMoveTowardTarget, actor, kKindHold);
        }
    } else if (mode == 2 || mode == 3) {
        const uint32_t cadence = mode == 2 ? kCadenceMode2 : kCadenceMode3;
        const uint32_t frames = load<uint32_t>(load<uint32_t>(ctx + kContextClock) + kClockFrames);
        if ((frames & cadence) == 0) call_game<void>(kMoveTowardTarget, actor, kKindIdle);
    }
    store<uint8_t>(load<uint32_t>(frame[0]) + kRecordState, kRecordStateDone);
}

namespace {

constexpr uint32_t kSituationCode = 0x0C09D400;   // ai_update_situation_code(actor)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;    // player_set_target_pos(record, mode, heading, x, z)

constexpr uint32_t kContextMatch = 8;             // word: match record
constexpr uint32_t kContextWorld = 4;             // word: world record
constexpr uint32_t kMatchHold = 216;              // match: word, 1 sends a mode-0 actor to slot 3
constexpr uint32_t kMatchSide = 60;               // match: word, a side number
constexpr uint32_t kWorldStop = 24;               // world: word, non-zero keeps the slot in the other modes
constexpr uint32_t kWorldBall = 14488;            // world: word, the ball record (z at +16)
constexpr uint32_t kWorldStamp = 14496;           // world: word, compared with the stamp the slot was set at
constexpr uint32_t kWorldControlSide = 14516;     // world: word, a control index
constexpr uint32_t kWorldFlag14680 = 14680;       // world: s8
constexpr uint32_t kWorldDrift = 14728;           // world: float, must share the ball z's sign
constexpr uint32_t kBallZ = 16;

constexpr uint32_t kActorSlot = 8;                // u8: the slot set by player_set_action_slot
constexpr uint32_t kActorFlag10 = 10;             // s8
constexpr uint32_t kActorMode11 = 11;             // u8: the actor's mode
constexpr uint32_t kActorCount = 12;              // u8: 3 or more ends some modes
constexpr uint32_t kActorDriftFlag = 20;          // byte, set to 1 when the drift matches the ball side
constexpr uint32_t kActorFlag80 = 80;             // u8
constexpr uint32_t kActorStamp = 140;             // word: the world stamp when the slot was set

constexpr uint32_t kPlayerSideNumber = 12;        // s8
constexpr uint32_t kMoveHeading = 132;            // movement record: word
constexpr uint32_t kMovePointX = 576, kMovePointZ = 580;   // movement record: floats

constexpr float kDriftBand = 0x1.633332p+3f;      // 11.0999994 (0x41319999)
constexpr uint32_t kCountLimit = 3;

}  // namespace

// ai_choose_actor_slot @0C09D218: chooses the actor's next slot from its mode (+11; when it is 0 the situation code is
// refreshed first and the mode re-read) and sets it with player_set_action_slot, which the original reaches by a tail branch.
//   mode 0: slot 3 while the match holds (+216 == 1); 0 when the flag +10 is set or one of the opposing control
//           targets accepts the actor; otherwise the movement record is sent to its AI point and the slot is 7.
//   mode 1: slot 5.   mode 2: slot 1 when +80 is 1, else the "other" choice below.
//   mode 3: slot 7 on the match side; 0 when the world's control side is the player's or the count reached 3;
//           else 2.
//   modes 4..6: (mode 4 only: flag +20 when the world's control side is the opponent's, the drift is within 11.1
//           and has the ball z's sign) slot 0 once the count reached 3, else the "other" choice.
//   other choice: slot 3 when the world flag +14680 is set, else 4.
//   other modes: the slot stays when the world's +24 is set or, with the stamp unchanged, the slot is 6 or 7;
//           otherwise slot 4.
void ai_choose_actor_slot(uint32_t actor, ContextPointer context) {
    const uint32_t ctx = context.address;
    constexpr uint32_t kKeep = 0xFFFFFFFF;
    uint32_t slot = kKeep;
    {
        GuestFrame frame(20);  // three saved registers, the return address and one local word
        const uint32_t player = load<uint32_t>(actor + kActorPlayer);
        const uint32_t movement = load<uint32_t>(actor + kActorRecord);
        if (load<int8_t>(actor + kActorMode11) == 0) call_game<void>(kSituationCode, actor);

        const auto count_reached = [&]() { return load<uint8_t>(actor + kActorCount) >= kCountLimit; };
        const auto other_choice = [&]() -> uint32_t {
            return load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldFlag14680) != 0 ? 3 : 4;
        };
        switch (load<uint8_t>(actor + kActorMode11)) {
            case 0:
                if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchHold) == 1) {
                    slot = 3;
                } else if (load<int8_t>(actor + kActorFlag10) != 0 ||
                           call_game<int32_t>(kTargetWinsRace, actor, opponent_target(ctx, player, kPlayerSide), 1) !=
                               0 ||
                           call_game<int32_t>(kTargetWinsRace, actor, opponent_target(ctx, player, kPlayerOtherSide),
                                              1) != 0) {
                    slot = 0;
                } else {
                    call_game<void>(kPickTargetPoint, player);
                    const uint32_t heading = load<uint32_t>(movement + kMoveHeading);
                    const float z = load<float>(movement + kMovePointZ);
                    const float x = load<float>(movement + kMovePointX);
                    call_game<void>(kSetTargetPos, movement, 4, heading, x, z);
                    store<uint8_t>(actor + kActorLatch, 0);
                    slot = 7;
                }
                break;
            case 1: slot = 5; break;
            case 2: slot = load<uint8_t>(actor + kActorFlag80) == 1 ? 1 : other_choice(); break;
            case 3: {
                const int32_t sideNumber = load<int8_t>(player + kPlayerSideNumber);
                const int32_t side = load<int8_t>(player + kPlayerSide);
                if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) == sideNumber) {
                    slot = 7;
                } else if (load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldControlSide) == side ||
                           count_reached()) {
                    slot = 0;
                } else {
                    slot = 2;
                }
                break;
            }
            case 4:
            case 5:
            case 6:
                if (load<uint8_t>(actor + kActorMode11) == 4) {
                    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
                    const int32_t otherSide = load<int8_t>(player + kPlayerOtherSide);
                    if (load<int32_t>(world + kWorldControlSide) == otherSide &&
                        kDriftBand > std::fabs(load<float>(world + kWorldDrift))) {
                        const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
                        store<uint32_t>(frame[0], ball);
                        const float ballZ = load<float>(ball + kBallZ);
                        const bool bothNegative = 0.0f > ballZ && 0.0f > load<float>(world + kWorldDrift);
                        const bool bothPositive =
                            !bothNegative && ballZ > 0.0f && load<float>(world + kWorldDrift) > 0.0f;
                        if (bothNegative || bothPositive) store<uint8_t>(actor + kActorDriftFlag, 1);
                    }
                }
                slot = count_reached() ? 0 : other_choice();
                break;
            default: {
                const uint32_t world = load<uint32_t>(ctx + kContextWorld);
                if (load<uint32_t>(world + kWorldStop) != 0) break;
                const uint32_t stamp = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldStamp);
                const bool unchanged = load<uint32_t>(actor + kActorStamp) == stamp;
                if (unchanged && (load<uint8_t>(actor + kActorSlot) == 6 || load<uint8_t>(actor + kActorSlot) == 7))
                    break;
                slot = 4;
                break;
            }
        }
    }
    if (slot != kKeep) tail_call_game<void>(kSetSlot, actor, slot);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09D5CE, ai_goal_guard_step, game::player::ai_goal_guard_step)
VS2_GAME_FUNCTION(0x0C09D218, ai_choose_actor_slot, game::player::ai_choose_actor_slot)
