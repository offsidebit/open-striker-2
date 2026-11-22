// Starting an AI record on the action entry it points to (+148), on a state change of the per-player AI dispatcher
// (0C05DE4E). The entry holds an object id (+4, u16), a turn mode (+11), a mirror flag (+10) and four numbers read as
// s8 +0, s16 +2, s8 +6 and s16 +8: the record's value (+212) runs from the s8 at +6 to the s16 at +8 while the
// player's time (+1184) runs from the s8 at +0 to the s16 at +2. The context (r14) is the match context. Field
// meanings beyond the code are not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kResetOnStateEntry = 0x0C070378;   // ai_reset_on_state_entry(record, player, 0)
constexpr uint32_t kEntryFactor = 0x0C0E25F4;         // ai_action_weight(ai record, object) -> float
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;     // ai_release_mode_flag(player, 1)
constexpr uint32_t kMarkContact = 0x0C062812;         // ai_mark_contact(record, player, object)

constexpr uint32_t kContextObjects = 56;              // word: object record per object id

constexpr uint32_t kRecordDescriptor = 0;             // word: descriptor (word +0 an id, word +84 a turn)
constexpr uint32_t kRecordObject = 4;                 // word: set to the entry's object record
constexpr uint32_t kRecordTurn = 20;                  // word
constexpr uint32_t kRecordLatch41 = 41;               // byte, cleared
constexpr uint32_t kRecordEntry = 148;                // word: the action entry
constexpr uint32_t kRecordActive = 208;               // byte, set to 1
constexpr uint32_t kRecordObjectId = 210;             // u16: copy of the entry's object id
constexpr uint32_t kRecordValue = 212;                // float: the interpolated value
constexpr uint32_t kRecordFactor = 216;               // float
constexpr uint32_t kRecordFlag20 = 220;               // byte: the object's flag 0x20 at +25
constexpr uint32_t kRecordMirror = 221;               // byte

constexpr uint32_t kEntryFirstTime = 0, kEntryFirstValue = 2;     // s8, s16
constexpr uint32_t kEntryObjectId = 4;                            // u16
constexpr uint32_t kEntrySecondTime = 6, kEntrySecondValue = 8;   // s8, s16
constexpr uint32_t kEntryMirror = 10;                             // s8
constexpr uint32_t kEntryTurnMode = 11;                           // u8

constexpr uint32_t kObjectKind = 0;                   // word of the object record
constexpr uint32_t kObjectTurn = 84;                  // word
constexpr uint32_t kObjectFlags25 = 25;               // byte: bit 0x20

constexpr uint32_t kPlayerFlags = 24;                 // word: bit 1 mirrors
constexpr uint32_t kPlayerHeadingA = 40, kPlayerHeadingB = 44;   // words
constexpr uint32_t kPlayerTime = 1184;                // float
constexpr uint32_t kPlayerAi = 3328;

constexpr uint32_t kDescriptorDoubled = 338;          // with object kind 3 the factor is doubled
constexpr uint32_t kObjectKindDoubled = 3;
constexpr uint32_t kObjectKindShift17 = 4, kObjectKindShift15 = 5;
constexpr float kShift17 = 17.0f, kShift15 = 15.0f;

bool player_mirrored(uint32_t player) { return ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0; }

// Takes the step off the value when the value is above it, else adds it.
void shift_value(uint32_t record, float step) {
    if (load<float>(record + kRecordValue) > step) {
        store<float>(record + kRecordValue, load<float>(record + kRecordValue) - step);
    } else {
        store<float>(record + kRecordValue, load<float>(record + kRecordValue) + step);
    }
}

}  // namespace

// ai_start_action_entry @0C05E624.
void ai_start_action_entry(uint32_t record, uint32_t player, ContextPointer context) {
    GuestFrame frame(28);   // five saved registers, the return address and the AI record as a local
    const uint32_t entry = load<uint32_t>(record + kRecordEntry);
    const uint32_t objectId = load<uint16_t>(entry + kEntryObjectId);
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * objectId);
    store<uint32_t>(frame[0], load<uint32_t>(player + kPlayerAi));
    call_game<void>(kResetOnStateEntry, record, player, 0);

    switch (load<uint8_t>(entry + kEntryTurnMode)) {
        case 1: store<uint32_t>(record + kRecordTurn, 0); break;
        case 2: {
            const uint32_t turn = load<uint32_t>(load<uint32_t>(record + kRecordDescriptor) + kObjectTurn);
            store<uint32_t>(record + kRecordTurn, player_mirrored(player) ? 0 - turn : turn);
            break;
        }
        case 3: {
            const uint32_t mirrored = player_mirrored(player) ? 1 : 0;
            uint32_t turn = load<uint32_t>(object + kObjectTurn);
            bool negate;
            if (mirrored == 0 && load<int8_t>(entry + kEntryMirror) == 0)
                negate = true;
            else
                negate = mirrored == 1 && load<int8_t>(entry + kEntryMirror) == 1;
            if (negate) turn = 0 - turn;
            store<uint32_t>(record + kRecordTurn, turn);
            break;
        }
        case 4: {
            const uint32_t difference =
                load<uint32_t>(player + kPlayerHeadingA) - load<uint32_t>(player + kPlayerHeadingB);
            store<int32_t>(record + kRecordTurn, static_cast<int16_t>(difference));
            break;
        }
        default: break;
    }

    store<int16_t>(record + kRecordObjectId, load<int16_t>(entry + kEntryObjectId));
    if (load<int16_t>(entry + kEntryFirstValue) == load<int8_t>(entry + kEntryFirstTime)) {
        store<float>(record + kRecordValue, static_cast<float>(load<int16_t>(entry + kEntrySecondValue)));
    } else if (load<int8_t>(entry + kEntrySecondTime) == load<int16_t>(entry + kEntrySecondValue)) {
        store<float>(record + kRecordValue, static_cast<float>(load<int8_t>(entry + kEntrySecondTime)));
    } else {
        const int32_t a = load<int8_t>(entry + kEntrySecondTime);
        const int32_t b = load<int8_t>(entry + kEntryFirstTime);
        const float fromA = static_cast<float>(a);
        const float sinceB = load<float>(player + kPlayerTime) - static_cast<float>(b);
        const float rise = static_cast<float>(static_cast<int32_t>(load<int16_t>(entry + kEntrySecondValue)) - a);
        const float run = static_cast<float>(static_cast<int32_t>(load<int16_t>(entry + kEntryFirstValue)) - b);
        store<float>(record + kRecordValue, fromA + (sinceB * rise) / run);
    }

    const int32_t mirror = load<int8_t>(entry + kEntryMirror);
    const uint8_t mirrorByte = player_mirrored(player) ? (mirror == 0 ? 1 : 0) : static_cast<uint8_t>(mirror);
    store<uint8_t>(record + kRecordMirror, mirrorByte);
    store<uint8_t>(record + kRecordFlag20, (load<int8_t>(object + kObjectFlags25) & 0x20) != 0 ? 1 : 0);
    store<uint8_t>(record + kRecordActive, 1);
    store<float>(record + kRecordFactor, call_game<float>(kEntryFactor, load<uint32_t>(frame[0]), object));
    if (load<uint32_t>(load<uint32_t>(record + kRecordDescriptor)) == kDescriptorDoubled &&
        load<uint32_t>(object + kObjectKind) == kObjectKindDoubled) {
        store<float>(record + kRecordFactor, load<float>(record + kRecordFactor) * (1.0f + 1.0f));
    }
    store<uint32_t>(record + kRecordObject, object);

    if (load<uint8_t>(record + kRecordMirror) == 1) {
        const uint32_t kind = load<uint32_t>(load<uint32_t>(record + kRecordObject) + kObjectKind);
        if (kind == kObjectKindShift17) {
            store<uint8_t>(record + kRecordMirror, 0);
            shift_value(record, kShift17);
        } else if (kind == kObjectKindShift15) {
            store<uint8_t>(record + kRecordMirror, 0);
            shift_value(record, kShift15);
        }
    }
    call_game<void>(kReleaseModeFlag, player, 1);
    call_game<void>(kMarkContact, record, player, object);
    store<uint8_t>(record + kRecordLatch41, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05E624, ai_start_action_entry, game::player::ai_start_action_entry)
