// Whether a player and his team's active player (team word +776) are paired in a move: the partner's current move
// must be of class 4, and then either the match state names the player in both its words +60/+64 while the
// partner's AI is in one of its ready states, or the player's planned object is of class 4 too and the context's
// pair record holds both players with the bits of their moves' pair numbers.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// ai_partner_pair_check(player) -> 1 or 0. The context (r14) is the match context: +8 the match state, +40 the pair record,
// +56 the object table, +0x4C the teams, +0xC4 the players.
int32_t partner_pair_check(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;   // r9, r11..r13, pr and 16 bytes of locals
    constexpr uint32_t kPairGetField = 0x0C07A8E8;     // obj_pair_get_field(pair, key, mask)
    constexpr uint32_t kMirroredPairNumbers = 0x0C192AF0;   // word per pair number: its mirrored counterpart

    constexpr uint32_t kPlayerNumber = 12;       // s8
    constexpr uint32_t kPlayerTeam = 15;         // s8
    constexpr uint32_t kPlayerFlags = 24;        // word: bit 1 mirrored
    constexpr uint32_t kPlayerObjectIndex = 68;  // s16
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kTeamActive = 776;        // word: player number
    constexpr uint32_t kAiMove = 628;            // word: the current move record
    constexpr uint32_t kAiPlannedObject = 768;   // u16: object index
    constexpr uint32_t kAiReadyA = 119, kAiReadyB = 741;   // s8: 1 when set
    constexpr uint32_t kAiStage = 964;           // u8: 2..4 count as ready
    constexpr uint32_t kMoveClass = 16;          // u8
    constexpr uint32_t kMoveFlag = 24;           // u8: 1 when set
    constexpr uint32_t kMovePairNumber = 100;    // word
    constexpr uint32_t kObjectClass = 16;        // u8
    constexpr uint32_t kStateFirst = 60, kStateSecond = 64;   // words: player numbers, -2 when unset
    constexpr uint32_t kContextState = 8, kContextPair = 40, kContextObjects = 56;

    constexpr int16_t kExcludedObject = 397;
    constexpr uint8_t kPairedClass = 4;
    constexpr int32_t kUnset = -2;
    constexpr uint8_t kWidePairNumber = 16;
    constexpr uint32_t kWidePairBits = 0x1E000, kPairBits = 0x1E00;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = match.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t partner = match.player(static_cast<int32_t>(load<uint32_t>(team + kTeamActive)));
    const uint32_t playerAi = load<uint32_t>(player + kPlayerAi);
    const uint32_t partnerAi = load<uint32_t>(partner + kPlayerAi);
    const uint32_t playerMove = load<uint32_t>(playerAi + kAiMove);
    const uint32_t partnerMove = load<uint32_t>(partnerAi + kAiMove);
    const uint32_t objectTable = load<uint32_t>(context.address + kContextObjects);
    const uint32_t plannedObject = load<uint32_t>(objectTable + 4 * load<uint16_t>(playerAi + kAiPlannedObject));

    if (load<int16_t>(player + kPlayerObjectIndex) == kExcludedObject) return 0;
    if (load<uint8_t>(partnerMove + kMoveClass) != kPairedClass) return 0;

    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const int32_t number = load<int8_t>(player + kPlayerNumber);
    if (load<int32_t>(state + kStateFirst) == number && load<int32_t>(state + kStateSecond) == number) {
        const uint8_t stage = load<uint8_t>(partnerAi + kAiStage);
        if (load<uint8_t>(partnerMove + kMoveFlag) == 1 && load<int8_t>(partnerAi + kAiReadyB) == 1 &&
            load<int8_t>(partnerAi + kAiReadyA) == 1 && (stage == 2 || stage == 3 || stage == 4)) {
            return 1;
        }
    }

    if (load<int32_t>(load<uint32_t>(context.address + kContextState) + kStateFirst) == kUnset) return 0;
    if (load<uint8_t>(plannedObject + kObjectClass) != kPairedClass) return 0;

    // The pair number of each move, mapped when its player is mirrored; only its low byte is kept.
    const auto pair_number = [](uint32_t who, uint32_t move) -> uint8_t {
        const uint32_t pairNumber = load<uint32_t>(move + kMovePairNumber);
        const bool mirrored = ((load<uint32_t>(who + kPlayerFlags) >> 1) & 1) != 0;
        return static_cast<uint8_t>(mirrored ? load<uint32_t>(kMirroredPairNumbers + 4 * pairNumber) : pairNumber);
    };
    const uint8_t playerPair = pair_number(player, playerMove);
    const uint8_t partnerPair = pair_number(partner, partnerMove);
    const uint32_t playerBits = playerPair == kWidePairNumber ? kWidePairBits : kPairBits;
    const uint32_t partnerBits = partnerPair == kWidePairNumber ? kWidePairBits : kPairBits;

    const uint32_t pair = load<uint32_t>(context.address + kContextPair);
    if (call_game<int32_t>(kPairGetField, pair, number, playerBits) == 0) return 0;
    if (call_game<int32_t>(kPairGetField, load<uint32_t>(context.address + kContextPair),
                           static_cast<int32_t>(load<int8_t>(partner + kPlayerNumber)), partnerBits) == 0) {
        return 0;
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06C6EC, ai_partner_pair_check, game::player::partner_pair_check)
