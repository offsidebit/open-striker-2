// Predicates on the match context and its records: team mark sign, idle and eligibility flags, special player ids and
// the kinds of a pair record.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
// +1 when the byte at +59 (+58 while the player's float at +1144 is positive) of the player's team record is zero,
// else -1.
int32_t team_mark_sign(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerSide = 14;     // s8: index into the context's team table
    constexpr uint32_t kPlayerForward = 1144;  // float
    constexpr uint32_t kTeamMarkForward = 58, kTeamMarkBack = 59;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    const bool forward = load<float>(player + kPlayerForward) > 0.0f;
    const int8_t mark = load<int8_t>(team + (forward ? kTeamMarkForward : kTeamMarkBack));
    return mark == 0 ? 1 : -1;
}

// True when the two entries a pair record points to (+15 and +14, signed bytes naming rows of the 36-byte table the
// context keeps at +12, rows start at +36) hold the kinds 8 and 37 in either order (byte +8 of a row) and the record's
// byte +12 matches the second one: 11 * the +14 index, plus 2 (first kind 8, second 37) or plus 9 (first 37, second 8).
int32_t pair_kinds_match(uint32_t pair, ContextPointer context) {
    constexpr uint32_t kPairFirst = 15, kPairSecond = 14, kPairSlot = 12;
    constexpr uint32_t kCtxRows = 12, kRowsHead = 36, kRowStride = 36, kRowKind = 8;
    constexpr int32_t kKindA = 8, kKindB = 37;
    constexpr int32_t kStride = 11, kOffsetAB = 2, kOffsetBA = 9;
    const uint32_t rows = load<uint32_t>(context.address + kCtxRows) + kRowsHead;
    const auto kind_of = [&](uint32_t field) {
        const int32_t index = load<int8_t>(pair + field);
        const uint32_t row = rows + kRowStride * static_cast<uint32_t>(index);
        return static_cast<int32_t>(load<int8_t>(row + kRowKind));
    };
    const auto slot_matches = [&](int32_t offset) {
        const int32_t slot = load<int8_t>(pair + kPairSlot);
        return slot == static_cast<int32_t>(kStride * load<int8_t>(pair + kPairSecond) + offset);
    };
    if (kind_of(kPairFirst) == kKindA && kind_of(kPairSecond) == kKindB && slot_matches(kOffsetAB)) return 1;
    if (kind_of(kPairFirst) != kKindB) return 0;
    if (kind_of(kPairSecond) != kKindA) return 0;
    return slot_matches(kOffsetBA) ? 1 : 0;
}

// True during play (state word +4 clear) for an AI in posture 1 (+0x2FE) whose +0x65 is clear and whose counter
// +0x4C is above 15.
int32_t player_check_idle_flag(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kStatePause = 0x04;
    constexpr uint32_t kAiPosture = 0x2FE, kAiBusy = 0x65, kAiCounter = 0x4C;
    constexpr int32_t kCounterMin = 15;
    const MatchContext ctx(context);
    if (load<uint32_t>(ctx.state() + kStatePause) != 0) return 0;
    if (load<uint8_t>(ai + kAiPosture) != 1) return 0;
    if (load<int8_t>(ai + kAiBusy) != 0) return 0;
    return static_cast<int32_t>(load<uint32_t>(ai + kAiCounter)) > kCounterMin ? 1 : 0;
}

// True when the player's id (+0x44 of the player the AI record points to) is one of the special ids 560, 561, 563,
// 564, 566 or 575..579.
int32_t player_type_is_special(uint32_t ai) {
    constexpr uint32_t kPlayerId = 0x44;  // s16
    static constexpr int16_t kSpecialIds[] = {575, 576, 560, 561, 563, 566, 564, 577, 578, 579};
    const int16_t id = load<int16_t>(load<uint32_t>(ai) + kPlayerId);
    for (const int16_t special : kSpecialIds) {
        if (id == special) return 1;
    }
    return 0;
}

// Toggles the record's +0x11D when it is not locked (+0x124 != 1) and its controller entry (36-byte entries from
// [context+0x0C]+0x24, indexed by the record's s8 +0x00) is enabled (+0x18 == 1), not of kind 37 (+0x08) and idle
// (+0x14 clear), and the controller's capability mask (table 0C192EDC, 44-byte rows indexed by the first word of
// [context+0x5C + 4 * index]) meets the context's word +0x44.
void player_eligible_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kLocked = 0x124;      // word
    constexpr uint32_t kToggle = 0x11D;      // byte
    constexpr uint32_t kIndex = 0x00;        // s8
    constexpr uint32_t kContextEntries = 0x0C, kEntriesStart = 0x24, kEntrySize = 36;
    constexpr uint32_t kEntryEnabled = 0x18, kEntryKind = 0x08, kEntryBusy = 0x14;
    constexpr int8_t kKindExcluded = 37;
    constexpr uint32_t kContextControllers = 0x5C, kContextMask = 0x44;
    constexpr uint32_t kMaskTable = 0x0C192EDC, kMaskRowSize = 44;
    if (load<uint32_t>(record + kLocked) == 1) return;
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kIndex)));
    const uint32_t entry = load<uint32_t>(context.address + kContextEntries) + kEntriesStart + kEntrySize * index;
    if (load<uint8_t>(entry + kEntryEnabled) != 1) return;
    if (load<int8_t>(entry + kEntryKind) == kKindExcluded) return;
    if (load<uint32_t>(entry + kEntryBusy) != 0) return;
    const uint32_t controller =
        load<uint32_t>(context.address + kContextControllers +
                       4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kIndex))));
    const uint32_t mask = load<uint32_t>(kMaskTable + kMaskRowSize * load<uint32_t>(controller));
    if ((load<uint32_t>(context.address + kContextMask) & mask) == 0) return;
    store<uint8_t>(record + kToggle, static_cast<uint8_t>(load<int8_t>(record + kToggle) ^ 1));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0A4C, player_team_mark_sign, game::player::team_mark_sign)
VS2_GAME_FUNCTION(0x0C0BB7F8, player_pair_kinds_match, game::player::pair_kinds_match)
VS2_GAME_FUNCTION(0x0C0E4B4E, player_check_idle_flag, game::player::player_check_idle_flag)
VS2_GAME_FUNCTION(0x0C0E132A, player_type_is_special, game::player::player_type_is_special)
VS2_GAME_FUNCTION(0x0C0FDBD2, player_eligible_check, game::player::player_eligible_check)
