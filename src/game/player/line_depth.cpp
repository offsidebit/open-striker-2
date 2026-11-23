// One step of an AI action record (the record and its player, as the AI update 0C06CC44 passes them): the depth
// value +0x20 chosen from where the player stands, scaled by the team's +0x48, then one of three action routines.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// Does nothing when the record's +0x4C is above 2 and the player's object kind (object +0x11) is 27, 28, 61 or 62.
// Otherwise sets the depth +0x20 (before scaling by the team's +0x48):
//  * world flag +0x3958 set: 53.5 beyond |x| = 47.5, else 54;
//  * kind 54: 54.5;
//  * beyond |x| = 50.5: 55 within |z| < 3.785, else 52.3;
//  * else 52.614 - (30 - |x|) * 3 / 28.
// Then the record's flag +0x5C is set to 1, after an action unless the AI's +0x15 is set. A "special" player has the
// object class byte +0x10 13 or 15, or kind 50 or 54. When the AI's +0x17 is 1 or the team's +0x78 is zero, a special
// player runs shot_apply_post_aim (a non-zero result returns without the flag), any other shot_adjust_aim. Otherwise a special
// player copies the event's +0x58 to +0x24 and clears the flag instead unless the event's +0x150 is set, any other
// runs shot_choose_aim.
void ai_record_set_depth(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 12;  // r13, pr and a slot
    constexpr uint32_t kRoutineA = 0x0C0F5F84;  // shot_apply_post_aim(record, player) -> zero to set the flag
    constexpr uint32_t kRoutineB = 0x0C0F5CBA;  // shot_adjust_aim(record, player)
    constexpr uint32_t kRoutineC = 0x0C0F5A9C;  // shot_choose_aim(record, player)
    constexpr uint32_t kPlayerSide = 0x0E, kPlayerObject = 0x44;  // s8, s16
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kObjectClass = 0x10, kObjectKind = 0x11;   // u8
    constexpr uint32_t kAiSkip = 0x15, kAiRole = 0x17;
    constexpr uint32_t kTeamDepthScale = 0x48, kTeamMode = 0x78;
    constexpr uint32_t kRecordDepth = 0x20, kRecordCopied = 0x24, kRecordLevel = 0x4C, kRecordFlag = 0x5C;
    constexpr uint32_t kWorldFlag = 0x3958;
    constexpr uint32_t kCtxEvent = 0x18, kEventValue = 0x58, kEventLatch = 0x150;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = match.team(load<int8_t>(player + kPlayerSide));
    store<uint32_t>(frame[0], team);  // kept in the original's frame slot
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t object = load<uint32_t>(
        match.object_array() + 4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerObject))));
    const uint8_t kind = load<uint8_t>(object + kObjectKind);
    if (load<int32_t>(record + kRecordLevel) > 2 && (kind == 27 || kind == 28 || kind == 61 || kind == 62)) return;

    float depth;
    if (load<int8_t>(match.world() + kWorldFlag) == 1) {
        depth = std::fabs(load<float>(player + kPlayerX)) > 47.5f ? 53.5f : 54.0f;
    } else if (load<uint8_t>(object + kObjectKind) == 54) {
        depth = 54.5f;
    } else if (std::fabs(load<float>(player + kPlayerX)) > 50.5f) {
        const float kCentreHalfWidth = float_from_bits(0x40723D70);  // 3.785
        depth = kCentreHalfWidth > std::fabs(load<float>(player + kPlayerZ)) ? 55.0f : float_from_bits(0x42513333);
    } else {
        const float kBase = float_from_bits(0x425274D1);  // 52.6140785
        const float inside = -std::fabs(load<float>(player + kPlayerX)) + 30.0f;
        depth = -(inside * 3.0f / 28.0f) + kBase;
    }
    store<float>(record + kRecordDepth, depth);
    store<float>(record + kRecordDepth, load<float>(team + kTeamDepthScale) * load<float>(record + kRecordDepth));

    if (load<int8_t>(ai + kAiSkip) == 0) {
        const uint8_t objectClass = load<uint8_t>(object + kObjectClass);
        const bool special = objectClass == 13 || kind == 50 || objectClass == 15 || kind == 54;
        const bool fromEvent = load<uint8_t>(ai + kAiRole) != 1 &&
                               load<uint32_t>(match.team(load<int8_t>(player + kPlayerSide)) + kTeamMode) != 0;
        if (!fromEvent) {
            if (special) {
                if (call_game<int32_t>(kRoutineA, record, player) != 0) return;
            } else {
                call_game<void>(kRoutineB, record, player);
            }
        } else if (special) {
            const uint32_t event = load<uint32_t>(context.address + kCtxEvent);
            store<float>(record + kRecordCopied, load<float>(event + kEventValue));
            if (load<uint32_t>(load<uint32_t>(context.address + kCtxEvent) + kEventLatch) == 0) {
                store<uint32_t>(record + kRecordFlag, 0);
                return;
            }
        } else {
            call_game<void>(kRoutineC, record, player);
        }
    }
    store<uint32_t>(record + kRecordFlag, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F58BA, ai_record_set_depth, game::player::ai_record_set_depth)
