// The AI's race test between an actor and a target player: who gets to his point first. The actor's cost is the
// time left to its point (a stored point and stamp while the actor's flag +10 holds, else its AI point and step
// count) plus 30, plus 35 / 20 more when the point lies more than 1/16 / 3/16 of a turn off the player's heading.
// The target's cost is the step count to his own AI point, plus 48 when he is on the player's side and his AI point
// lies within an eighth of a turn of his side's reference heading; a fast ball (+20 above 8.33) heading within 3/8
// of a turn of the target's own heading makes a target cost below 35 count as 511. With `findNearest` set, the
// target is first replaced by the player nearest to the actor's point on his side. Used by the actor steps
// (ai/goal_guard.cpp and the actor step dispatchers); the context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPickTargetPoint = 0x0C0E447E;   // player_ai_pick_target_point(player)
constexpr uint32_t kFindNearest = 0x0C0A27E8;       // sub_0c0a27e8(side, &number, x, z)

constexpr uint32_t kContextAngle = 0;               // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;               // word: world record; +4 is the frame counter
constexpr uint32_t kContextControls = 76;           // control record per side; s16 +102 a reference heading
constexpr uint32_t kContextPlayers = 196;           // player record per player index
constexpr uint32_t kWorldClock = 4;
constexpr uint32_t kWorldBall = 14488;              // world: word, the ball record
constexpr uint32_t kBallHeading = 6;                // ball: s16
constexpr uint32_t kBallSpeed = 20;                 // ball: float
constexpr uint32_t kControlHeading = 102;

constexpr uint32_t kActorPlayer = 0, kActorMovement = 4;
constexpr uint32_t kActorStored = 10;               // s8: the stored point (+144, +160, +168) is valid
constexpr uint32_t kActorSkipTurn = 13;             // u8: 1 skips the heading penalties
constexpr uint32_t kActorStamp = 144;               // word: frame the stored point is reached at
constexpr uint32_t kActorStoredX = 160, kActorStoredZ = 168;   // floats

constexpr uint32_t kPlayerNumber = 12;              // s8
constexpr uint32_t kPlayerSide = 14;                // s8
constexpr uint32_t kPlayerHeading = 44;             // word: binary angle
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiHeading = 132;                // AI record: s16
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;   // AI record: floats
constexpr uint32_t kAiSteps = 584;                  // AI record: word, steps to the AI point

constexpr int32_t kActorBase = 30, kOffSixteenth = 35, kOffThreeSixteenths = 20;
constexpr int32_t kSixteenthTurn = 4095, kThreeSixteenths = 12287, kEighthTurn = 8191, kThreeEighths = 24575;
constexpr int32_t kTargetSlow = 120, kTargetAligned = 48, kTargetFastBallLimit = 35, kTargetFastBall = 511;
constexpr float kFastBall = 0x1.0AAAA8p+3f;         // 8.33333206 (0x41055554)

uint32_t absolute_u16(int16_t value) {
    return static_cast<uint16_t>(value >= 0 ? value : -static_cast<int32_t>(value));
}

}  // namespace

// sub_0c0a2c86 @0C0A2C86: 1 when the actor's cost exceeds the target's (the target gets there first), else 0.
int32_t ai_target_wins_race(uint32_t actor, uint32_t target, uint32_t findNearest, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Six saved registers, two saved floats, the return address and three local words: the nearest player's number
    // (+0), the actor's movement record (+4) and `findNearest` (+8).
    GuestFrame frame(48);
    const uint32_t nearestSlot = frame[0], movementSlot = frame[4], modeSlot = frame[8];
    store<uint32_t>(modeSlot, findNearest);
    const uint32_t player = load<uint32_t>(actor + kActorPlayer);

    int32_t actorCost;
    int32_t pointX, pointZ;
    if (load<int8_t>(actor + kActorStored) != 0 && load<int32_t>(actor + kActorStamp) > 0) {
        const int32_t stamp = load<int32_t>(actor + kActorStamp);
        const float storedX = load<float>(actor + kActorStoredX);
        actorCost = stamp - load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldClock);
        pointX = static_cast<int32_t>(op_ftrc(storedX));
        pointZ = static_cast<int32_t>(op_ftrc(load<float>(actor + kActorStoredZ)));
    } else {
        store<uint32_t>(movementSlot, load<uint32_t>(actor + kActorMovement));
        call_game<void>(kPickTargetPoint, player);
        const uint32_t movement = load<uint32_t>(movementSlot);
        actorCost = load<int32_t>(movement + kAiSteps);
        pointX = static_cast<int32_t>(op_ftrc(load<float>(movement + kAiPointX)));
        pointZ = static_cast<int32_t>(op_ftrc(load<float>(movement + kAiPointZ)));
    }

    if (load<uint8_t>(actor + kActorSkipTurn) != 1) {
        const float z = static_cast<float>(pointZ);
        const float x = static_cast<float>(pointX);
        const auto heading_offset = [&]() {
            const float dz = z - load<float>(player + kPlayerZ);
            const float dx = x - load<float>(player + kPlayerX);
            const int16_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(ctx + kContextAngle), dx, dz));
            return static_cast<int16_t>(static_cast<uint32_t>(static_cast<uint16_t>(angle)) -
                                        load<uint32_t>(player + kPlayerHeading));
        };
        // The angle is computed once for the sign and once more for the magnitude, as the original does.
        const int32_t offset = heading_offset() >= 0 ? heading_offset() : -static_cast<int32_t>(heading_offset());
        const int32_t magnitude = static_cast<uint16_t>(offset);
        if (magnitude > kSixteenthTurn) actorCost += kOffSixteenth;
        if (magnitude > kThreeSixteenths) actorCost += kOffThreeSixteenths;
    }
    actorCost += kActorBase;

    if (load<uint32_t>(modeSlot) == 1) {
        const int32_t side = load<int8_t>(target + kPlayerSide);
        call_game<void>(kFindNearest, static_cast<uint32_t>(side), nearestSlot, static_cast<float>(pointX),
                        static_cast<float>(pointZ));
        if (load<int32_t>(nearestSlot) != load<int8_t>(target + kPlayerNumber)) {
            target = load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(nearestSlot));
        }
    }

    call_game<void>(kPickTargetPoint, target);
    int32_t targetCost = load<int32_t>(load<uint32_t>(target + kPlayerAi) + kAiSteps);
    if (targetCost > kTargetSlow && load<int8_t>(target + kPlayerSide) == load<int8_t>(player + kPlayerSide)) {
        const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
        const uint32_t ai = load<uint32_t>(target + kPlayerAi);
        const float dz = load<float>(ai + kAiPointZ) - load<float>(target + kPlayerZ);
        const float dx = load<float>(ai + kAiPointX) - load<float>(target + kPlayerX);
        const int16_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
        const int32_t side = load<int8_t>(target + kPlayerSide);
        const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
        const int16_t off = static_cast<int16_t>(static_cast<int32_t>(load<int16_t>(control + kControlHeading)) -
                                                 static_cast<int32_t>(static_cast<uint16_t>(angle)));
        if (!(static_cast<int32_t>(absolute_u16(off)) >= kEighthTurn)) targetCost += kTargetAligned;
    }
    if (!(targetCost >= kTargetFastBallLimit)) {
        const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
        if (load<float>(ball + kBallSpeed) > kFastBall) {
            const uint32_t ai = load<uint32_t>(target + kPlayerAi);
            const uint32_t ballNow = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
            const int16_t off = static_cast<int16_t>(static_cast<int32_t>(load<int16_t>(ballNow + kBallHeading)) -
                                                     static_cast<int32_t>(load<int16_t>(ai + kAiHeading)));
            if (!(static_cast<int32_t>(absolute_u16(off)) >= kThreeEighths)) targetCost = kTargetFastBall;
        }
    }
    return actorCost > targetCost ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A2C86, ai_target_wins_race, game::player::ai_target_wins_race)
