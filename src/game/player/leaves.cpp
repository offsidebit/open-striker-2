// Small leaf predicates and lookups of the player code: idle and type checks, angle classes and the animation
// pointers for action codes.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAiAction = 0xC7;     // u8 in the AI record: the action code
constexpr uint32_t kKeySize = 0x3C;      // bytes per animation key record
constexpr uint32_t kRecordAnims = 0x04;  // word in an animation owner record: address of its animation table

// The angle |a| of a 16-bit angle difference, as the game computes it.
uint32_t angle_magnitude(int32_t difference) {
    const int32_t wrapped = static_cast<int16_t>(difference);
    return static_cast<uint16_t>(wrapped >= 0 ? wrapped : -wrapped);
}

}  // namespace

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

// Class of the angle `angle` against the record's angles: `matched` when it equals one of the two at +0x60/+0x62,
// else 3 when it lies within 16383 (a quarter turn) of the one at +0x5C, else 2.
int32_t player_angle_near_class(uint32_t record, uint32_t angle, int32_t matched) {
    constexpr uint32_t kAngleA = 0x60, kAngleB = 0x62;  // u16
    constexpr uint32_t kReference = 0x5C;               // s16
    constexpr uint32_t kQuarterTurn = 16383;
    const uint32_t value = angle & 0xFFFF;
    if (value == load<uint16_t>(record + kAngleA) || value == load<uint16_t>(record + kAngleB)) return matched;
    const int32_t difference = static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(record + kReference)) - angle);
    return angle_magnitude(difference) >= kQuarterTurn ? 2 : 3;
}

// Extrapolates the 16-bit value +0x3E by twice its change from +0x3C (+0x3E + 2 * (+0x3C - +0x3E)), unless the change
// points the other way than the product of the floats +0x1C and +0x20 (a positive product wants a non-negative
// change, any other a negative one): then +0x3C itself.
int32_t player_clamp_angle_idx(uint32_t record) {
    constexpr uint32_t kCurrent = 0x3C, kPrevious = 0x3E;  // s16
    constexpr uint32_t kFactorA = 0x1C, kFactorB = 0x20;   // floats
    const int32_t previous = load<int16_t>(record + kPrevious);
    const int32_t change = static_cast<int16_t>(load<int16_t>(record + kCurrent) - previous);
    const float product = load<float>(record + kFactorA) * load<float>(record + kFactorB);
    const int32_t extrapolated = previous + change + change;
    const bool agrees = product > 0.0f ? change >= 0 : change < 0;
    return agrees ? extrapolated : load<int16_t>(record + kCurrent);
}

// The animation keys for action codes 57..61 (consecutive key records after the third table entry of `owner`), or
// that entry itself for other codes.
uint32_t player_anim_ptr_actions_57_61(uint32_t ai, uint32_t /*unused*/, uint32_t owner) {
    constexpr uint32_t kEntry = 8;
    constexpr uint8_t kFirst = 57, kLast = 61;
    const uint32_t base = load<uint32_t>(load<uint32_t>(owner + kRecordAnims) + kEntry);
    const uint8_t action = load<uint8_t>(ai + kAiAction);
    if (action >= kFirst && action <= kLast) return base + kKeySize * (action - kFirst + 1);
    return base;
}

// The animation keys for action codes 52..55 (after the second table entry of `owner`), or that entry itself.
uint32_t player_anim_ptr_actions_52_55(uint32_t ai, uint32_t /*unused*/, uint32_t owner) {
    constexpr uint32_t kEntry = 4;
    constexpr uint8_t kFirst = 52, kLast = 55;
    const uint32_t base = load<uint32_t>(load<uint32_t>(owner + kRecordAnims) + kEntry);
    const uint8_t action = load<uint8_t>(ai + kAiAction);
    if (action >= kFirst && action <= kLast) return base + kKeySize * (action - kFirst + 1);
    return base;
}

// The animation keys of the shared object (object 1 of the context's object array, its table entry at +0x10), two
// key records on for action code 126.
uint32_t player_anim_ptr_action_7e(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kSharedObject = 1;
    constexpr uint32_t kEntry = 0x10;
    constexpr uint8_t kAction = 126;
    const MatchContext ctx(context);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * kSharedObject);
    const uint32_t base = load<uint32_t>(load<uint32_t>(object + kRecordAnims) + kEntry);
    return load<uint8_t>(ai + kAiAction) == kAction ? base + 2 * kKeySize : base;
}

// Updates the team's side code (+0x31C) from where its reference player (+0x318) stands along x relative to the
// team's origin (+0x58): the record's byte +0x19 beyond +2184, +0x1A below -2184, +0x18 in between. A change stores
// the previous code in the record's +0x0B.
void player_action_range_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordTeam = 0x08;  // u8
    constexpr uint32_t kRecordChanged = 0x0B;
    constexpr uint32_t kRecordCodeWithin = 0x18, kRecordCodeBeyond = 0x19, kRecordCodeBelow = 0x1A;  // s8
    constexpr uint32_t kTeamReference = 0x318;  // word: player number
    constexpr uint32_t kTeamSideCode = 0x31C;   // word
    constexpr uint32_t kTeamOrigin = 0x58;      // s16
    constexpr uint32_t kPlayerX = 0x2C;         // word in the player record
    constexpr int32_t kRange = 2184;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam)));
    const uint32_t reference = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamReference)));
    const int32_t offset = static_cast<int16_t>(load<uint32_t>(reference + kPlayerX) -
                                                static_cast<uint32_t>(load<int16_t>(team + kTeamOrigin)));
    const uint32_t previous = load<uint32_t>(team + kTeamSideCode);
    uint32_t codeField = kRecordCodeWithin;
    if (offset > kRange) codeField = kRecordCodeBeyond;
    else if (offset < -kRange) codeField = kRecordCodeBelow;
    store<uint32_t>(team + kTeamSideCode, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + codeField))));
    if (load<uint32_t>(team + kTeamSideCode) != previous) store<uint8_t>(record + kRecordChanged, static_cast<uint8_t>(previous));
}

// When the 16-bit change from +0x3E to +0x3C is at least 1820, takes the record's code for that direction (+0x50 for
// a non-negative change, +0x51 for a negative one) as the team's side code (+0x31C), keeping the previous code in the
// record's +0x0B, unless it is already the current one.
void player_angle_abs_diff(uint32_t record, ContextPointer context) {
    constexpr uint32_t kCurrent = 0x3C, kPrevious = 0x3E;  // s16
    constexpr uint32_t kRecordTeam = 0x08;                  // u8
    constexpr uint32_t kRecordChanged = 0x0B;
    constexpr uint32_t kCodeForward = 0x50, kCodeBackward = 0x51;  // u8
    constexpr uint32_t kTeamSideCode = 0x31C;
    constexpr uint32_t kMinimumTurn = 1820;
    const MatchContext ctx(context);
    const int32_t change = static_cast<int16_t>(load<int16_t>(record + kCurrent) - load<int16_t>(record + kPrevious));
    if (angle_magnitude(change) < kMinimumTurn) return;
    const uint32_t current = load<uint32_t>(ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam))) + kTeamSideCode);
    const uint32_t code = load<uint8_t>(record + (change >= 0 ? kCodeForward : kCodeBackward));
    if (code == current) return;
    store<uint8_t>(record + kRecordChanged, static_cast<uint8_t>(current));
    store<uint32_t>(ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam))) + kTeamSideCode, code);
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
    const uint32_t controller = load<uint32_t>(context.address + kContextControllers +
                                               4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kIndex))));
    const uint32_t mask = load<uint32_t>(kMaskTable + kMaskRowSize * load<uint32_t>(controller));
    if ((load<uint32_t>(context.address + kContextMask) & mask) == 0) return;
    store<uint8_t>(record + kToggle, static_cast<uint8_t>(load<int8_t>(record + kToggle) ^ 1));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E4B4E, player_check_idle_flag, game::player::player_check_idle_flag)
VS2_GAME_FUNCTION(0x0C0E132A, player_type_is_special, game::player::player_type_is_special)
VS2_GAME_FUNCTION(0x0C1024AC, player_angle_near_class, game::player::player_angle_near_class)
VS2_GAME_FUNCTION(0x0C0F23BA, player_clamp_angle_idx, game::player::player_clamp_angle_idx)
VS2_GAME_FUNCTION(0x0C0EE9DC, player_anim_ptr_actions_57_61, game::player::player_anim_ptr_actions_57_61)
VS2_GAME_FUNCTION(0x0C0EE9A8, player_anim_ptr_actions_52_55, game::player::player_anim_ptr_actions_52_55)
VS2_GAME_FUNCTION(0x0C0ED920, player_anim_ptr_action_7e, game::player::player_anim_ptr_action_7e)
VS2_GAME_FUNCTION(0x0C0F1404, player_action_range_check, game::player::player_action_range_check)
VS2_GAME_FUNCTION(0x0C0F0FF4, player_angle_abs_diff, game::player::player_angle_abs_diff)
VS2_GAME_FUNCTION(0x0C0FDBD2, player_eligible_check, game::player::player_eligible_check)
