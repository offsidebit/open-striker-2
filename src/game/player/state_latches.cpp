// Per-frame state latches and small selectors of the player code.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {

// Latches the player's current state into its "previous" slots when the update flag (+0x17) is set - the word +0x34
// into +0x38 and the bytes +0x65, +0x18 and +0x339 into the byte after each - then clears the event state when the
// team and the match call for it. (The original shares its second half with another routine.)
void player_latch_prev_state(uint32_t player, ContextPointer context) {
    constexpr uint32_t kUpdateFlag = 0x17;
    constexpr uint32_t kCurrentWord = 0x34, kPreviousWord = 0x38;
    constexpr uint32_t kModeByte = 0x65, kPreviousModeByte = 0x66;
    constexpr uint32_t kStateByte = 0x18, kPreviousStateByte = 0x19;
    constexpr uint32_t kSlotByte = 0x339, kPreviousSlotByte = 0x33A;
    constexpr uint32_t kActive = 0x08, kOwner = 0x04;
    constexpr uint32_t kTeamFlagA = 0xC0, kTeamFlagB = 0xC1;
    constexpr uint32_t kContextObject = 0x34, kObjectType = 0x10;
    constexpr uint32_t kWorldFlag = 0x38C4, kWorldOwner = 0x38A8;
    constexpr uint32_t kEventHeading = 0x1C, kEventHeadingB = 0x20;
    constexpr uint32_t kClearedWordA = 0x24, kClearedWordB = 0x28, kClearedWordC = 0x2C, kClearedWordD = 0x30;
    constexpr uint32_t kClearedByte = 0x68;
    constexpr int16_t kObjectTypeA = 14, kObjectTypeB = 16, kObjectTypeC = 17;
    if (load<int8_t>(player + kUpdateFlag) == 0) return;
    store<uint32_t>(player + kPreviousWord, load<uint32_t>(player + kCurrentWord));
    store<uint8_t>(player + kPreviousModeByte, load<uint8_t>(player + kModeByte));
    store<uint8_t>(player + kPreviousStateByte, load<uint8_t>(player + kStateByte));
    store<uint8_t>(player + kPreviousSlotByte, load<uint8_t>(player + kSlotByte));

    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    if (load<uint32_t>(player + kActive) == 0) return;
    const int8_t flag = load<int8_t>(team + kTeamFlagA);
    const int16_t type = load<int16_t>(load<uint32_t>(context.address + kContextObject) + kObjectType);
    const bool forced = type == kObjectTypeA || type == kObjectTypeB || type == kObjectTypeC ||
                        load<int8_t>(team + kTeamFlagB) != flag;
    if (!forced) {
        if (flag != 0) return;
        if (load<int8_t>(ctx.world() + kWorldFlag) == 0) return;
        if (load<uint32_t>(ctx.world() + kWorldOwner) == load<uint32_t>(player + kOwner)) return;
    }
    store<uint32_t>(player + kClearedWordA, 0);
    store<uint32_t>(player + kEventHeading, 0xFFFFFFFFu);
    store<uint32_t>(player + kEventHeadingB, 0xFFFFFFFFu);
    store<uint32_t>(player + kClearedWordB, 0);
    store<uint32_t>(player + kClearedWordC, 0);
    store<uint32_t>(player + kClearedWordD, 0);
    store<uint8_t>(player + kStateByte, 0);
    store<uint8_t>(player + kClearedByte, 0);
    store<uint8_t>(player + kSlotByte, 0);
}

// Picks the player's action byte (+0xC7) from the type byte of its descriptor (+0x12) and the match record's mode byte
// (+0xE4): mode 0 gives 31 (type 4), 28 (type 3) or 1; mode 1 gives 31 (4), 26 (2) or 2; mode 2 gives 29 (3), 27 (2)
// or 3; any other mode gives 2.
void player_anim_pick_state(uint32_t player, uint32_t match) {
    constexpr uint32_t kMatchRecord = 0xD00, kMatchMode = 0xE4;
    constexpr uint32_t kDescriptorType = 0x12;
    constexpr uint32_t kActionByte = 0xC7;
    const uint32_t record = load<uint32_t>(match + kMatchRecord);
    const uint32_t descriptor = load<uint32_t>(player);
    const uint32_t type = load<uint8_t>(descriptor + kDescriptorType);
    const uint32_t mode = load<uint8_t>(record + kMatchMode);
    uint8_t action;
    switch (mode) {
        case 0: action = type == 4 ? 31 : type == 3 ? 28 : 1; break;
        case 1: action = type == 4 ? 31 : type == 2 ? 26 : 2; break;
        case 2: action = type == 3 ? 29 : type == 2 ? 27 : 3; break;
        default: action = 2; break;
    }
    store<uint8_t>(player + kActionByte, action);
}

// Float rate factor for an animation: 1.2 by default, 1.8 or 0.5 in a few action cases of the record (+0xCC/+0xCD),
// or the player's own float at +0xBB4 when none applies.
float player_anim_rate_factor(uint32_t player, uint32_t record, ContextPointer context) {
    constexpr uint32_t kObjectTable = 0x0C;      // context: base of 0x24-byte entries, indexed by the team byte
    constexpr uint32_t kEntryOffset = 0x24, kEntryStride = 0x24, kEntryCode = 8;
    constexpr uint32_t kRecordTeamByte = 0x0E;
    constexpr uint32_t kRecordAction = 0xCC, kRecordSubAction = 0xCD;
    constexpr uint32_t kContextFlagRecord = 0x18, kContextFlag = 0x7D;
    constexpr uint32_t kOwnFactor = 0xBB4;
    constexpr int8_t kEntryCodeSpecial = 37;
    const float kDefault = float_from_bits(0x3F999999);
    const float kHigh = float_from_bits(0x3FE66666);
    const float kHalf = float_from_bits(0x3F000000);
    const uint32_t table = load<uint32_t>(context.address + kObjectTable);
    const int32_t team = load<int8_t>(player + kRecordTeamByte);
    const uint32_t entry = table + kEntryOffset + kEntryStride * static_cast<uint32_t>(team);
    const uint8_t action = load<uint8_t>(record + kRecordAction);
    if (load<int8_t>(entry + kEntryCode) == kEntryCodeSpecial) {
        if (action == 21 || action == 22) return kDefault;
        return load<float>(player + kOwnFactor);
    }
    if (action != 23) {
        const uint8_t sub = load<uint8_t>(record + kRecordSubAction);
        if (sub != 7) return sub == 8 ? kHalf : kDefault;
        const uint32_t flagRecord = load<uint32_t>(context.address + kContextFlagRecord);
        if (load<int8_t>(flagRecord + kContextFlag) != 0) return kHigh;
    }
    return load<float>(player + kOwnFactor);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E8414, player_latch_prev_state, game::player::player_latch_prev_state)
VS2_GAME_FUNCTION(0x0C0EF030, player_anim_pick_state, game::player::player_anim_pick_state)
VS2_GAME_FUNCTION(0x0C0BAB74, player_anim_rate_factor, game::player::player_anim_rate_factor)
