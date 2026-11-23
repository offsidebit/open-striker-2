// Action selection that also seeks the matching animation key.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTypePriority = 0x0C0688BC;  // ai_type_priority(player, owner, selector)
constexpr uint32_t kAdvanceKeys = 0x0C0EF0CE;   // player_anim_advance_keys(player, cursor*, count)
constexpr uint32_t kPickState = 0x0C0EF030;     // player_anim_pick_state(player, match)
constexpr uint32_t kTeamUpdatePose = 0x0C0E6B64;  // ai_update_pose(team, flag)

}  // namespace

// Chooses the player's action byte (+0xC7) from its situation, then returns the animation key of the owner's first
// entry advanced by 60 bytes for every (key class x key count): the class follows the chosen action (0 for the idle
// actions, 1/2 for the actions 26..31 which are also rewritten to 3/2, 4/5 for 7 and 10, 6 or 3 for 5 and 8 depending
// on speeds in the world record, 8..12 for the 117..119 and 20..22 groups), the count comes from ai_type_priority.
// `mode` 1 and 8 take the descriptor-driven branch; the others only look at the two flag bytes +127/+128.
uint32_t player_select_action_key(uint32_t player, uint32_t match, uint32_t owner, uint32_t mode_arg,
                                  ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // six saved registers and 16 bytes of locals
    constexpr uint32_t kOwnerAnims = 4;
    constexpr uint32_t kPlayerAction = 199, kPlayerObject = 68, kPlayerGate = 208, kPlayerAttach = 117;
    constexpr uint32_t kPlayerFlagA = 127, kPlayerFlagB = 128;
    constexpr uint32_t kMatchTeam = 3328, kTeamGate = 208, kTeamHold = 556, kTeamMode = 964;
    constexpr uint32_t kMatchSlot = 12, kStateSlot = 204, kWorldReach = 12, kWorldRecord = 14488;
    constexpr uint32_t kRecordA = 20, kRecordB = 24, kObjectType = 17, kKeySize = 60;
    constexpr uint8_t kAttached = 4;
    const float kSpeedLimit = float_from_bits(0x4131C71B);  // 11.1111
    const SavedMacl savedMacl;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], owner);
    store<uint8_t>(frame[12], static_cast<uint8_t>(mode_arg));
    store<uint32_t>(frame[0], load<uint32_t>(load<uint32_t>(owner + kOwnerAnims)));
    const uint32_t count = call_game<uint32_t>(kTypePriority, player, load<uint32_t>(frame[4]), 0u);
    const uint32_t team = load<uint32_t>(match + kMatchTeam);

    const auto set_action = [&](uint8_t action) { store<uint8_t>(player + kPlayerAction, action); };
    const auto pick_default = [&] { call_game<void>(kPickState, player, match); };
    const auto attached_else = [&](uint8_t action) {
        if (load<uint8_t>(player + kPlayerAttach) == kAttached)
            set_action(action);
        else
            pick_default();
    };

    const uint8_t incoming = load<uint8_t>(player + kPlayerAction);
    const bool kept =
        incoming == 20 || incoming == 21 || incoming == 22 || incoming == 117 || incoming == 118 || incoming == 119;
    if (!kept) {
        const uint32_t mode = load<uint8_t>(frame[12]);
        if (mode == 1 || mode == 8) {
            if (load<int32_t>(player + kPlayerObject) != -1 && load<int8_t>(player + kPlayerGate) == 0) {
                const uint32_t id = load<uint32_t>(player + kPlayerObject);
                const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * id);
                switch (load<uint8_t>(object + kObjectType)) {
                    case 10:
                        if (id == 42 || id == 351 || id == 362 || id == 363 || id == 399) {
                            attached_else(7);
                        } else if (id == 43) {
                            attached_else(10);
                        } else {
                            call_game<void>(kPickState, player, match);
                        }
                        break;
                    case 7: attached_else(7); break;
                    case 8:
                    case 9: pick_default(); break;
                    case 15: break;
                    case 22:
                    case 23:
                        if (load<int8_t>(team + kTeamGate) == 0)
                            pick_default();
                        else if (load<int8_t>(team + kTeamHold) == 0)
                            pick_default();
                        break;
                    default:
                        if (load<int8_t>(player + kPlayerFlagA) == 1 || load<int8_t>(player + kPlayerFlagB) == 1)
                            set_action(8);
                        else
                            pick_default();
                        break;
                }
            }
        } else if (load<int8_t>(player + kPlayerFlagA) != 1 && load<int8_t>(player + kPlayerFlagB) != 1) {
            pick_default();
        } else {
            const int32_t id = load<int32_t>(player + kPlayerObject);
            if (id == -1)
                set_action(8);
            else if (id == 43)
                attached_else(10);
            else
                attached_else(7);
        }
    }

    // The class of the chosen action.
    uint32_t key_class;
    switch (load<uint8_t>(player + kPlayerAction)) {
        case 5:
        case 8: {
            const uint32_t world = ctx.world();
            constexpr uint32_t kSlow = 6, kNormal = 3;
            key_class = kNormal;
            if (load<int32_t>(world + kWorldReach) > 20 || load<uint8_t>(team + kTeamMode) == 4) {
                key_class = kSlow;
            } else if (load<int8_t>(match + kMatchSlot) == load<int32_t>(ctx.state() + kStateSlot)) {
                store<uint32_t>(frame[8], world);
                const uint32_t record = load<uint32_t>(world + kWorldRecord);
                if (load<float>(record + kRecordA) > kSpeedLimit)
                    key_class = kSlow;
                else if (!(load<float>(record + kRecordB) > kSpeedLimit))
                    key_class = kNormal;
                else
                    key_class = kSlow;
            }
            break;
        }
        case 7: key_class = 4; break;
        case 10: key_class = 5; break;
        case 26:
        case 29:
            key_class = 1;
            set_action(3);
            break;
        case 28:
        case 31:
            key_class = 2;
            set_action(2);
            break;
        case 117: key_class = 8; break;
        case 118: key_class = 9; break;
        case 119: key_class = 10; break;
        case 22:
        case 21: key_class = 11; break;
        case 20: key_class = 12; break;
        default: key_class = 0; break;
    }
    store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize * (key_class * count));
    call_game<void>(kAdvanceKeys, match, frame[0], count);
    return load<uint32_t>(frame[0]);
}

// The animation key for the actions 109..116 (and the fallback table lookup for every other action): the key of the
// owner's entry 3 is advanced by 60 bytes for every (key class x key count), then stepped on by
// player_anim_advance_keys. The actions 109..113 and 116 give the fixed classes 10..13, 16 (110: 9); 114 and 115 take
// 14
// or 15 from bit 1 of the record's word +24 and the sign of the distance of a stored position (+44 plus the player
// record's +84, mirrored by the bit) from the world record's halfword +6; the other actions build the class from
// the context state's byte +88 and mode word +84 (modes 1 and 2 add one key without stepping and mode 0 steps).
uint32_t player_select_action_key_entry3(uint32_t player, uint32_t record, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // four saved registers and eight bytes of locals
    constexpr uint32_t kOwnerAnims = 4, kEntryOffset = 12, kKeySize = 60;
    constexpr uint32_t kPlayerAction = 199, kPlayerRecord = 0, kRecordWord = 24, kRecordPosition = 44;
    constexpr uint32_t kPlayerRecordOffset = 84, kCtxWorld = 4, kWorldRecord = 14488, kRecordHalf = 6;
    constexpr uint32_t kCtxState = 16, kStateLevel = 88, kStateMode = 84;
    constexpr uint32_t kClassTable = 0x0C16DBC4;
    constexpr uint32_t kSelector = 3;
    const SavedMacl savedMacl;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], owner);
    store<uint32_t>(frame[0], load<uint32_t>(load<uint32_t>(owner + kOwnerAnims) + kEntryOffset));
    const uint32_t count = call_game<uint32_t>(kTypePriority, player, load<uint32_t>(frame[4]), kSelector);
    const auto advance_by = [&](uint32_t key_class) {
        store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize * (key_class * count));
    };
    const auto step = [&] { call_game<void>(kAdvanceKeys, record, frame[0], count); };
    const auto bit_one = [&] { return (load<uint32_t>(record + kRecordWord) >> 1) & 1u; };

    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    switch (load<uint8_t>(player + kPlayerAction)) {
        case 110:
            advance_by(9);
            step();
            break;
        case 109:
            advance_by(10);
            step();
            break;
        case 111:
            advance_by(11);
            step();
            break;
        case 112:
            advance_by(12);
            step();
            break;
        case 113:
            advance_by(13);
            step();
            break;
        case 116:
            advance_by(16);
            step();
            break;
        case 114:
        case 115: {
            const uint32_t bit = static_cast<uint8_t>(bit_one());
            store<uint32_t>(frame[4], bit);
            uint32_t flag = bit == 1 ? 1 : 0;
            int32_t offset =
                static_cast<int32_t>(load<uint32_t>(load<uint32_t>(player + kPlayerRecord) + kPlayerRecordOffset));
            if (load<uint32_t>(frame[4]) == 1) offset = -offset;
            const uint32_t record_word = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldRecord);
            const int32_t sum = static_cast<int32_t>(load<uint32_t>(record + kRecordPosition)) + offset;
            const int32_t difference = static_cast<int16_t>(load<int16_t>(record_word + kRecordHalf) - sum);
            if (difference < 0) flag = load<uint32_t>(frame[4]) == 1 ? 0 : 1;
            advance_by(14 + static_cast<uint8_t>(flag));
            step();
            break;
        }
        default: {
            const uint32_t level = load<uint8_t>(state + kStateLevel);
            const uint32_t mode = load<uint32_t>(state + kStateMode);
            if (level > 3) {
                uint32_t extra = 0;
                if (mode == 2)
                    extra = bit_one() != 0 ? 1 : 2;
                else if (mode == 1)
                    extra = bit_one() != 0 ? 2 : 1;
                advance_by(2 * extra + load<uint32_t>(kClassTable + 4 * level));
                step();
                break;
            }
            advance_by(load<uint32_t>(kClassTable + 4 * level));
            if (mode == 0) {
                step();
            } else if (mode == 1) {
                if (bit_one() == 0) store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize);
            } else if (mode == 2) {
                if (bit_one() == 1) store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize);
            }
            break;
        }
    }
    return load<uint32_t>(frame[0]);
}

// Chooses between the actions 37 and 38 (when the action is not one of 107, 108, 120..122 already) from the world's
// reach flag +272 of the context record at +20, then returns the animation key of the owner's entry 2 advanced by 60
// bytes for every (key class x key count) and stepped on by player_anim_advance_keys. Action 37 gives the class
// 0, 2 or 3 depending on the slot state, a track point at most 47.06 units away and a world flag (+14700); action 38
// gives 4 or 5 from the world record's float +8 (47.5 units) and the sides in the world and match state; the actions
// 107, 108, 120, 121 and 122 give 8, 9, 6, 7 and 10.
uint32_t player_select_action_key_entry2_action_37_38(uint32_t player, uint32_t record, uint32_t owner,
                                                      ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // five saved registers and 20 bytes of locals
    constexpr uint32_t kOwnerAnims = 4, kEntryOffset = 8, kKeySize = 60, kSelector = 2;
    constexpr uint32_t kPlayerAction = 199, kPlayerRecord = 0, kRecordType = 17;
    constexpr uint32_t kCtxFlags = 20, kFlagsWord = 272, kCtxWorld = 4, kCtxState = 8, kCtxSlots = 76;
    constexpr uint32_t kRecordSlot = 14, kRecordMode = 13, kRecordSide = 12, kSlotMode = 731;
    constexpr uint32_t kWorldNear = 15504, kWorldSide = 14504, kWorldLock = 14712, kWorldFlag = 14700;
    constexpr uint32_t kWorldRecord = 14488, kRecordReach = 8, kStateSide = 60, kStateCount = 72;
    constexpr uint32_t kTrackEntry = 20, kTrackPoint = 0x0C071E08;
    constexpr int32_t kNone = -2, kCountLimit = 30;
    const float kTrackLimit = float_from_bits(0x423C3D70), kReachLimit = float_from_bits(0x423E0000);
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], owner);
    store<uint32_t>(frame[0], load<uint32_t>(load<uint32_t>(owner + kOwnerAnims) + kEntryOffset));
    const uint32_t count = call_game<uint32_t>(kTypePriority, player, load<uint32_t>(frame[4]), kSelector);
    const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);

    uint8_t action = load<uint8_t>(player + kPlayerAction);
    if (action != 107 && action != 108 && action != 120 && action != 121 && action != 122) {
        const uint32_t flags = load<uint32_t>(context.address + kCtxFlags);
        store<uint8_t>(player + kPlayerAction, load<uint32_t>(flags + kFlagsWord) == 0 ? 37 : 38);
    }
    action = load<uint8_t>(player + kPlayerAction);

    uint32_t key_class = 0;
    if (action == 37) {
        const uint32_t slot =
            load<uint32_t>(context.address + kCtxSlots +
                           4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kRecordSlot))));
        bool stand = load<int8_t>(slot + kSlotMode) == 3 && load<int8_t>(record + kRecordMode) != 0;
        if (stand && load<int8_t>(world + kWorldNear) != 1 &&
            load<int32_t>(world + kWorldSide) == load<int8_t>(record + kRecordSide)) {
            stand = false;
        }
        if (stand && load<int32_t>(world + kWorldLock) == kNone) stand = false;
        if (stand) {
            const uint32_t type = load<uint8_t>(load<uint32_t>(player + kPlayerRecord) + kRecordType);
            stand = type == 2 || type == 13 || type == 14;
        }
        if (stand) {
            call_game<void>(kTrackPoint, world, kTrackEntry, frame[12]);
            if (kTrackLimit > load<float>(frame[12])) stand = false;
        }
        if (stand) key_class = load<int32_t>(world + kWorldFlag) == kNone ? 2 : 3;
    } else if (action == 38) {
        const uint32_t reach_record = load<uint32_t>(world + kWorldRecord);
        store<uint32_t>(frame[8], reach_record);
        const float reach = load<float>(reach_record + kRecordReach);
        const float distance = 0.0f > reach ? -reach : reach;
        const int32_t side = load<int8_t>(record + kRecordSide);
        if (kReachLimit > distance)
            key_class = 4;
        else if (load<int32_t>(world + kWorldSide) != side)
            key_class = 5;
        else if (load<int32_t>(state + kStateSide) != side)
            key_class = 4;
        else
            key_class = load<int32_t>(state + kStateCount) > kCountLimit ? 4 : 5;
    } else if (action == 107) {
        key_class = 8;
    } else if (action == 108) {
        key_class = 9;
    } else if (action == 120) {
        key_class = 6;
    } else if (action == 121) {
        key_class = 7;
    } else if (action == 122) {
        key_class = 10;
    }
    store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize * (key_class * count));
    call_game<void>(kAdvanceKeys, record, frame[0], count);
    return load<uint32_t>(frame[0]);
}

// Returns the animation key `count` key groups into the owner's track, where count is a quarter of the word +12 of
// the owner's +12 record and each group spans as many 60-byte keys as the stride table (0C16DC1C) gives for the
// context's +0x10 record byte +88; the keys are then advanced (player_anim_advance_keys) from there by that count.
uint32_t player_anim_seek_track(uint32_t /*unused*/, uint32_t player, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 16;  // return address, MACL and two local words
    constexpr uint32_t kLocalKey = 0, kLocalPlayer = 4;
    constexpr uint32_t kOwnerTrack = 4, kOwnerCount = 12, kRecordWord = 12;
    constexpr uint32_t kCtxStrideRecord = 0x10, kStrideSelector = 88;  // byte of that record
    constexpr uint32_t kStrideTable = 0x0C16DC1C;                       // words indexed by the selector
    constexpr int32_t kCountDivisor = 4;
    constexpr uint32_t kKeySize = 60;
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kLocalPlayer], player);
    store<uint32_t>(frame[kLocalKey], load<uint32_t>(load<uint32_t>(owner + kOwnerTrack) + kRecordWord));
    const uint32_t selector = load<uint8_t>(load<uint32_t>(context.address + kCtxStrideRecord) + kStrideSelector);
    const int32_t total = load<int32_t>(load<uint32_t>(owner + kOwnerCount) + kRecordWord);
    const uint32_t stride = load<uint32_t>(kStrideTable + 4 * selector);
    const int32_t count = game_div(total, kCountDivisor);
    const uint32_t keys = multiply_32(multiply_32(static_cast<uint32_t>(count), stride), kKeySize);
    store<uint32_t>(frame[kLocalKey], load<uint32_t>(frame[kLocalKey]) + keys);
    call_game<void>(kAdvanceKeys, load<uint32_t>(frame[kLocalPlayer]), frame[kLocalKey], count);
    return load<uint32_t>(frame[kLocalKey]);
}

// Chooses the player's action byte (+0xC7) from the object it interacts with (+0x44, -1 for none: the owner stands
// in), then returns the animation key of the owner's first entry advanced by 60 bytes for every (key class x key
// count) and stepped on by player_anim_advance_keys. With `mode` 1, the gate +208 clear and an object of type 7, 9
// or 10, the objects 42/351/362/363/399 give 7 (attached, +117 = 4) or 5 (+117 = 3 or 5), object 43 gives 10 or 5,
// and other objects of type 7 give 8 after switching the team's mode +964 from 1 to 2 (and clearing the state's
// slot +76 when it is the match's side); every other choice falls back to action 2, which also clears the team's
// gate +208 in mode-record kind 2 when the team's +480 is clear. Modes 7 and 8 give 5; the flag bytes +127/+128, the
// object ids and the stance byte +130 against the team's +65 decide the rest (25, 10, 7, 5 or 8). The key class is
// 5, 2, 3, 4 or 1 for the actions 25, 8, 7, 10 and 9/5, else 0.
uint32_t player_select_target_action_key(uint32_t player, uint32_t match, uint32_t owner, uint32_t mode_arg,
                                         ContextPointer context) {
    constexpr uint32_t kFrameBytes = 60;  // six saved registers, pr, MACL and 28 bytes of locals
    constexpr uint32_t kLocalCursor = 0;
    constexpr uint32_t kOwnerAnims = 4, kKeySize = 60;
    constexpr uint32_t kPlayerAction = 199, kPlayerObject = 68, kPlayerGate = 208, kPlayerAttach = 117;
    constexpr uint32_t kPlayerFlagA = 127, kPlayerFlagB = 128, kPlayerStance = 130;
    constexpr uint32_t kMatchTeam = 3328, kMatchSide = 12;
    constexpr uint32_t kTeamGate = 208, kTeamHold = 480, kTeamMode = 964, kTeamStance = 65;
    constexpr uint32_t kTeamPoseSource = 132, kTeamPose = 96, kTeamPoseLatch = 103;
    constexpr uint32_t kCtxModeRecord = 52, kModeKind = 16, kStateSlot = 76, kObjectType = 17;
    constexpr int32_t kNoObject = -1;
    constexpr uint32_t kClearedSlot = 0xFFFFFFFE;  // -2
    constexpr uint8_t kAttached = 4;
    const SavedMacl savedMacl;
    const MatchContext ctx(context);

    const uint32_t team = load<uint32_t>(match + kMatchTeam);
    const int32_t objectId = load<int32_t>(player + kPlayerObject);
    const uint32_t object =
        objectId == kNoObject ? owner : load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(objectId));
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kLocalCursor], load<uint32_t>(load<uint32_t>(owner + kOwnerAnims)));
    const int32_t id = load<int32_t>(player + kPlayerObject);
    const uint8_t attach = load<uint8_t>(player + kPlayerAttach);
    const uint8_t objectType = load<uint8_t>(object + kObjectType);
    const uint32_t count = call_game<uint32_t>(kTypePriority, player, owner, 0u);
    const uint32_t mode = mode_arg & 0xFF;

    const auto set_action = [&](uint8_t action) { store<uint8_t>(player + kPlayerAction, action); };
    const auto plain_action = [&] {
        set_action(2);
        if (load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeKind) != 2) return;
        if (load<uint32_t>(team + kTeamHold) != 0) return;
        store<uint8_t>(team + kTeamGate, 0);
    };
    const auto in_group = [](int32_t value) {
        return value == 42 || value == 351 || value == 362 || value == 363 || value == 399;
    };

    if (mode == 1 && load<int8_t>(player + kPlayerGate) == 0 && load<int32_t>(player + kPlayerObject) != kNoObject &&
        (objectType == 7 || objectType == 10 || objectType == 9)) {
        if (in_group(id)) {
            if (attach == kAttached)
                set_action(7);
            else if (attach == 3 || attach == 5)
                set_action(5);
            else
                plain_action();
        } else if (load<int32_t>(player + kPlayerObject) == 43) {
            if (attach == kAttached)
                set_action(10);
            else if (attach == 3 || attach == 5)
                set_action(5);
            else
                plain_action();
        } else if (load<uint8_t>(object + kObjectType) != 7 || load<uint8_t>(team + kTeamMode) != 1) {
            set_action(5);
        } else {
            store<uint8_t>(team + kTeamMode, 2);
            store<uint32_t>(team + kTeamPose, load<uint32_t>(team + kTeamPoseSource));
            call_game<void>(kTeamUpdatePose, team, 1);
            store<uint8_t>(team + kTeamPoseLatch, 1);
            if (load<uint32_t>(ctx.state() + kStateSlot) == static_cast<uint32_t>(load<int8_t>(match + kMatchSide))) {
                store<uint32_t>(ctx.state() + kStateSlot, kClearedSlot);
            }
            set_action(8);
        }
    } else if (mode == 8 || mode == 7) {
        set_action(5);
    } else if (load<int8_t>(player + kPlayerFlagA) == 0 && load<int8_t>(player + kPlayerFlagB) == 0) {
        plain_action();
    } else if (load<int32_t>(player + kPlayerObject) == 43) {
        if (attach == kAttached)
            set_action(10);
        else if (attach == 3)
            set_action(5);
        else
            plain_action();
    } else if (in_group(id)) {
        if (attach == kAttached)
            set_action(7);
        else if (attach == 3)
            set_action(5);
        else
            plain_action();
    } else {
        const uint8_t stance = load<uint8_t>(player + kPlayerStance);
        if ((stance == 1 && load<int8_t>(team + kTeamStance) == 2) ||
            (stance == 2 && load<int8_t>(team + kTeamStance) == 8)) {
            set_action(25);
        } else if (load<int32_t>(player + kPlayerObject) != kNoObject && load<uint8_t>(object + kObjectType) == 10) {
            set_action(5);
        } else {
            set_action(8);
        }
    }

    uint32_t key_class;
    switch (load<uint8_t>(player + kPlayerAction)) {
        case 25: key_class = 5; break;
        case 8: key_class = 2; break;
        case 7: key_class = 3; break;
        case 10: key_class = 4; break;
        case 9:
        case 5: key_class = 1; break;
        default: key_class = 0; break;
    }
    store<uint32_t>(frame[kLocalCursor], load<uint32_t>(frame[kLocalCursor]) + kKeySize * (key_class * count));
    call_game<void>(kAdvanceKeys, match, frame[kLocalCursor], count);
    return load<uint32_t>(frame[kLocalCursor]);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EED88, player_select_action_key, game::player::player_select_action_key)
VS2_GAME_FUNCTION(0x0C0ED948, player_select_action_key_entry3, game::player::player_select_action_key_entry3)
VS2_GAME_FUNCTION(0x0C0EE7A0, player_select_action_key_entry2_action_37_38,
                  game::player::player_select_action_key_entry2_action_37_38)
VS2_GAME_FUNCTION(0x0C0EE95A, player_anim_seek_track, game::player::player_anim_seek_track)
VS2_GAME_FUNCTION(0x0C0EDC8C, player_select_target_action_key, game::player::player_select_target_action_key)
