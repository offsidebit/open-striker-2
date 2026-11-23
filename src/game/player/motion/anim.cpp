// Animation pointer lookups of the player code: which animation key an action code selects.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActionCode = 199;   // u8 in the player record: the action code
constexpr uint32_t kKeySize = 60;       // bytes per animation key record

}  // namespace

// Animation key for the player's current action code: the base key of the match's first team animation plus a
// multiple of 60 bytes per action (49 -> +0, 50 -> +60, 51 -> +120, then 82..85, 92, 96, 101, 125 -> +180..+600).
uint32_t player_anim_key_for_action(uint32_t player, ContextPointer context) {
    constexpr uint32_t kObjectArray = 0x38, kObjectOwner = 24;  // ctx+0x38 -> +24 -> +4 -> +20
    struct Action {
        uint8_t code;
        uint16_t offset;
    };
    static constexpr Action kActions[] = {{49, 0},   {50, 60},  {51, 120}, {82, 180},  {83, 240}, {84, 300},
                                          {85, 360}, {92, 420}, {96, 480}, {101, 540}, {125, 600}};
    const uint32_t action = load<uint8_t>(player + kActionCode);
    const uint32_t owner = load<uint32_t>(context_word(context, kObjectArray) + kObjectOwner);
    uint32_t key = load<uint32_t>(load<uint32_t>(owner + 4) + 20);
    for (const Action& entry : kActions) {
        if (action == entry.code) return key + entry.offset;
    }
    return key;
}

// Picks the animation key of an owner for a player: the owner's first key, moved to the second or third one by a
// random roll (x5, truncated: 0 -> +60, 1 -> +120) when the match is in its early phase (counter +32 of the clock
// record below 120), no pause flag (+76 of the action table) is set and the AI's +76 counter is above 60. The first
// argument is unused.
uint32_t player_anim_pick_random(uint32_t /*unused*/, uint32_t player, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kClockCounter = 32, kPauseFlag = 76, kAiCounter = 76;
    constexpr int32_t kEarlyLimit = 120, kCounterMin = 60;
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    const float kRollScale = 5.0f;
    const GuestFrame frame(kFrameBytes);
    uint32_t key = load<uint32_t>(load<uint32_t>(owner + 4));
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    if (static_cast<int32_t>(load<uint32_t>(context_word(context, kCtxClock) + kClockCounter)) >= kEarlyLimit)
        return key;
    if (load<uint32_t>(context_word(context, kCtxControlRecord) + kPauseFlag) != 0) return key;
    if (!(static_cast<int32_t>(load<uint32_t>(ai + kAiCounter)) > kCounterMin)) return key;
    const float roll = call_game<float>(refs::kRandomAbs);
    const uint32_t choice = op_ftrc(roll * kRollScale);
    if (choice == 0) {
        key += kKeySize;
    } else if (choice == 1) {
        key += 2 * kKeySize;
    }
    return key;
}

// Animation pointer for the player's action codes 62..76, 123, 124 and 127 (and a table-driven step for any other
// code): entry 3 of the owner's animation table plus 60 bytes per action in the order 62, 124, 63, 123, 64, 65, 67,
// 66, 68, 69, 70, 74, 75, 76, 71, 72, 73, 127 starting at step 4. The second argument is unused.
uint32_t player_anim_ptr_actions_62_127(uint32_t player, uint32_t /*unused*/, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kOwnerAnims = 4, kEntryOffset = 12, kStepTable = 0x0C16DBF0, kContextState = 16, kStateStep = 88;
    static constexpr uint8_t kOrder[] = {62, 124, 63, 123, 64, 65, 67, 66, 68, 69, 70, 74, 75, 76, 71, 72, 73, 127};
    uint32_t key = load<uint32_t>(load<uint32_t>(owner + kOwnerAnims) + kEntryOffset);
    const uint32_t action = load<uint8_t>(player + kActionCode);
    for (uint32_t step = 0; step < sizeof kOrder; ++step) {
        if (action == kOrder[step]) return key + kKeySize * (4 + step);
    }
    const uint32_t row = load<uint8_t>(context_word(context, kContextState) + kStateStep);
    return key + kKeySize * load<uint32_t>(kStepTable + 4 * row);
}

// Seeks the animation of the owner's entry 4: its key advanced by the key count scaled by the action class of the
// player (actions 23, 91, 24, 80 -> 0 keys, 20 -> 2, 126 -> 3, others 1), then stepped on for the second player
// argument by player_anim_advance_keys. Returns the resulting key.
uint32_t player_anim_seek_entry4_by_class(uint32_t player, uint32_t stepped, uint32_t owner) {
    constexpr uint32_t kFrameBytes = 24;  // pr, macl and 16 bytes of locals
    constexpr uint32_t kOwnerAnims = 4, kEntryOffset = 16;
    constexpr uint32_t kTypePriority = 0x0C0688BC, kAdvanceKeys = 0x0C0EF0CE;
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], player);
    store<uint32_t>(frame[12], stepped);
    store<uint32_t>(frame[8], owner);
    store<uint32_t>(frame[0], load<uint32_t>(load<uint32_t>(owner + kOwnerAnims) + kEntryOffset));
    const uint32_t count = call_game<uint32_t>(kTypePriority, load<uint32_t>(frame[4]), load<uint32_t>(frame[8]), 4u);
    const uint32_t action = load<uint8_t>(load<uint32_t>(frame[4]) + kActionCode);
    uint32_t classes;
    if (action == 23 || action == 91 || action == 24 || action == 80) {
        classes = 0;
    } else if (action == 22 || action == 21 || action == 2) {
        classes = 1;
    } else if (action == 20) {
        classes = 2;
    } else if (action == 126) {
        classes = 3;
    } else {
        classes = 1;
    }
    store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kKeySize * (classes * count));
    call_game<void>(kAdvanceKeys, load<uint32_t>(frame[12]), frame[0], count);
    return load<uint32_t>(frame[0]);
}

// The current key of the record's second animation (entry 1, mode 1): starts from entry 1 of the owner's key table,
// lets ai_type_priority say how many keys there are and steps forward with player_anim_advance_keys for `player`.
uint32_t player_anim_key_1(uint32_t passthrough, uint32_t player, uint32_t record) {
    constexpr uint32_t kFrameBytes = 16;  // pr and 12 bytes of locals
    constexpr uint32_t kKeyTable = 4, kEntry = 1, kMode = 1;
    constexpr uint32_t kTypePriority = 0x0C0688BC, kAdvanceKeys = 0x0C0EF0CE;
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[8], player);
    store<uint32_t>(frame[4], record);
    store<uint32_t>(frame[0], load<uint32_t>(load<uint32_t>(record + kKeyTable) + 4 * kEntry));
    const int32_t count = call_game<int32_t>(kTypePriority, passthrough, load<uint32_t>(frame[4]), kMode);
    call_game<void>(kAdvanceKeys, load<uint32_t>(frame[8]), frame[0], count);
    return load<uint32_t>(frame[0]);
}

// Sets the player's action to 87 and picks one of the owner's animation keys at random: a roll scaled by the action
// table's float +44 and divided by 6 selects the key one step on (60 bytes) for controller kind 3, the same key for
// kind
// 2 and a roll of 0, and two steps on for everything else (including a roll of 1).
uint32_t player_action_set_87_pick_anim(uint32_t player, uint32_t record, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kControllerTable = 324, kRecordController = 13, kOwnerAnims = 4;
    constexpr uint32_t kRandomScale = 44;       // float in the action table
    constexpr uint32_t kFrameBytes = 12;        // r13, pr and 4 bytes of locals
    constexpr uint8_t kActionHeld = 87;
    const float kDivisor = float_from_bits(0x40C00000);  // 6.0
    const GuestFrame frame(kFrameBytes);
    const uint32_t table = context_word(context, kCtxControlRecord);
    uint32_t key = load<uint32_t>(load<uint32_t>(owner + kOwnerAnims));
    store<uint8_t>(frame[0], load<uint8_t>(table + kControllerTable +
                                           static_cast<uint32_t>(load<int8_t>(record + kRecordController))));
    store<uint8_t>(player + kActionCode, kActionHeld);
    const float roll = call_game<float>(refs::kRandomAbs);
    float scaled = roll * load<float>(context_word(context, kCtxControlRecord) + kRandomScale);
    scaled = scaled / kDivisor;
    const uint32_t choice = op_ftrc(scaled);
    if (choice == 1) {
        key += 2 * kKeySize;
    } else {
        const uint32_t controller = load<uint8_t>(frame[0]);
        if (controller == 2) {
            // unchanged
        } else if (controller == 3) {
            key += kKeySize;
        } else {
            key += 2 * kKeySize;
        }
    }
    return key;
}

// Sets the player's action code to the held action (87), or to the alternative hold (88) when the record's
// controller (byte +13, through the context's action table at +0x18 + 324) is 4, 5 or 6. Returns the first
// animation key record of `owner`, or the next one for the alternative hold.
uint32_t player_action_set_87_88(uint32_t player, uint32_t record, uint32_t owner, ContextPointer context) {
    constexpr uint32_t kControllerTable = 324;  // offset in the table pointed to by the context's +0x18
    constexpr uint32_t kRecordController = 13;  // s8 in the record
    constexpr uint32_t kOwnerAnims = 4;
    constexpr uint8_t kActionHeld = 87, kActionHeldAlt = 88;
    const uint32_t table = context_word(context, kCtxControlRecord) + kControllerTable;
    uint32_t key = load<uint32_t>(load<uint32_t>(owner + kOwnerAnims));
    const uint32_t controller = static_cast<uint8_t>(load<int8_t>(table + load<int8_t>(record + kRecordController)));
    if (controller == 4 || controller == 5 || controller == 6) {
        store<uint8_t>(player + kActionCode, kActionHeldAlt);
    } else {
        store<uint8_t>(player + kActionCode, kActionHeld);
    }
    const uint32_t action = load<uint8_t>(player + kActionCode);
    if (action == kActionHeldAlt) key += kKeySize;  // only the alternative hold uses the next key record
    return key;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EE6B2, player_anim_key_for_action, game::player::player_anim_key_for_action)
VS2_GAME_FUNCTION(0x0C0EDB7C, player_anim_pick_random_early_phase, game::player::player_anim_pick_random)
VS2_GAME_FUNCTION(0x0C0EDC38, player_anim_pick_random_early_phase_second_entry, game::player::player_anim_pick_random)
VS2_GAME_FUNCTION(0x0C0EEA2C, player_anim_ptr_actions_62_127, game::player::player_anim_ptr_actions_62_127)
VS2_GAME_FUNCTION(0x0C0EE58A, player_anim_seek_entry4_by_class, game::player::player_anim_seek_entry4_by_class)
VS2_GAME_FUNCTION(0x0C0ED83E, player_anim_key_1, game::player::player_anim_key_1)
VS2_GAME_FUNCTION(0x0C0EDB22, player_action_set_87_pick_anim, game::player::player_action_set_87_pick_anim)
VS2_GAME_FUNCTION(0x0C0EDAD0, player_action_set_87_88, game::player::player_action_set_87_88)
