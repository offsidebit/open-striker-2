// An action step called by the action dispatcher 0C0DB000 (its result is the next action code): move the player's AI
// target to where the player stands, or - now and then - a short random step along a classified angle.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {

// Returns 7, the action code the dispatcher stores (its caller's byte +0x3C4).
//  * When the player's team has its word +0x78 at 1, the angle is a half turn (0x7FFF) and a step is possible;
//    otherwise player_classify_pose_flags decides (non-zero low byte) and writes the angle.
//  * A step happens when a random roll r satisfies 1 > r * 18 / 4. Its length is another roll + 0.5, and the angle
//    turns by another half turn when the event's point (context +0x18, +0x20) has negative z.
//  * player_move_to(ai, 2, ai +0x84, 1, stepped x, z) for a step, otherwise (ai, 1, ai +0x84, 1, x, z).
int32_t player_move_or_random_step(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // r11..r13, fr15, pr and three local words
    constexpr uint32_t kClassifyPose = 0x0C0E16C0;  // player_classify_pose_flags(side, &angle) -> flags
    constexpr uint32_t kMoveTo = 0x0C0C86E4;        // player_move_to(ai, mode, value, flag, x, z)
    constexpr uint32_t kPlayerSide = 0x0E;          // s8
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kAiMoveValue = 0x84;         // word handed to player_move_to
    constexpr uint32_t kTeamFixedAngle = 0x78;      // word: 1 skips the classification
    constexpr uint32_t kCtxEvent = 0x18, kEventZ = 0x20;
    constexpr uint32_t kHalfTurn = 0x7FFF;
    constexpr float kRollScale = 0x1.1ffffep+4f;    // game value 17.9999981 (0x418FFFFF)
    constexpr float kRollDivisor = 4.0f;
    constexpr float kMinStep = 0.5f;
    constexpr int32_t kModeStand = 1, kModeStep = 2, kMoveFlag = 1;
    constexpr int32_t kActionCode = 7;

    const GuestFrame frame(kFrameBytes);
    const uint32_t angleSlot = frame[0];  // the classification writes the angle here
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t team = MatchContext(context).team(load<int8_t>(player + kPlayerSide));
    uint32_t flags;
    if (load<uint32_t>(team + kTeamFixedAngle) == 1) {
        store<uint32_t>(angleSlot, kHalfTurn);
        flags = 1;
    } else {
        flags = call_game<uint32_t>(kClassifyPose, static_cast<int32_t>(load<int8_t>(player + kPlayerSide)), angleSlot);
    }

    if ((flags & 0xFF) != 0) {
        const float roll = call_game<float>(refs::kRandomAbs);
        if (1.0f > roll * kRollScale / kRollDivisor) {
            const float length = call_game<float>(refs::kRandomAbs) * 1.0f + kMinStep;
            const uint32_t event = load<uint32_t>(context.address + kCtxEvent);
            if (0.0f > load<float>(event + kEventZ)) store<uint32_t>(angleSlot, load<uint32_t>(angleSlot) + kHalfTurn);
            const math::SineCosine direction = math::fsca_sin_cos(load<uint32_t>(angleSlot) & 0xFFFF);
            const float offsetX = direction.sin * length;
            const float offsetZ = direction.cos * length;
            call_game<void>(kMoveTo, ai, kModeStep, load<uint32_t>(ai + kAiMoveValue), kMoveFlag,
                            load<float>(player + kPlayerX) + offsetX, load<float>(player + kPlayerZ) + offsetZ);
            return kActionCode;
        }
    }
    call_game<void>(kMoveTo, ai, kModeStand, load<uint32_t>(ai + kAiMoveValue), kMoveFlag,
                    load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    return kActionCode;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DC504, player_move_or_random_step, game::player::player_move_or_random_step)
