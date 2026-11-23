// What happens to an AI state record when its player's state (the s16 at player +68) changes: the previous and the
// new state code are recorded, the heading accumulated in the record is applied, a batch of per-state bytes is reset
// and a few state-specific clean-ups run. Most of the record's byte fields are only known by offset. The context
// (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kUpdateRolePose = 0x0C0E68E0;   // player_ai_update_role_pose(ai, mode)
constexpr uint32_t kEvaluate = 0x0C0E25F4;         // ai_action_weight(ai, entry) -> float
constexpr uint32_t kTestFlags = 0x0C0E4C66;        // player_test_flags_0x18(player) -> 1 when set

// Fields of the match context and the records it points to.
constexpr uint32_t kContextState = 8;       // word: match state record
constexpr uint32_t kContextPhase = 52;      // word: record whose s16 at +16 is the match phase
constexpr uint32_t kPhaseCode = 16;
constexpr uint32_t kStateSlotA = 196, kStateSlotB = 200;   // words in the match state record, -2 for none

// Fields of the AI state record.
constexpr uint32_t kRecordEntry = 0;        // word: entry record; its first word is a code (397 tested)
constexpr uint32_t kRecordHeading = 12;     // word: the heading applied last
constexpr uint32_t kRecordTurn = 20;        // word: heading accumulated since, cleared here
constexpr uint32_t kRecordKeepHeading = 41; // s8: 1 = take the heading from the AI record instead
constexpr uint32_t kRecordPrevState = 142;  // s16: previous state code
constexpr uint32_t kRecordState = 140;      // s16: current state code
constexpr uint32_t kRecordLatch = 112;      // s8: 1 moves to the latch below
constexpr uint32_t kRecordLatched = 113;    // s8
constexpr uint32_t kRecordCopyFlag = 114;   // s8: 1 = copy the saved block
constexpr uint32_t kRecordBlock = 224;      // 52 bytes, refreshed from the saved copy at +276
constexpr uint32_t kRecordSavedBlock = 276;
constexpr uint32_t kRecordBlockBytes = 52;
constexpr uint32_t kRecordVector = 232;     // three floats and a word, cleared when there is no latch
constexpr uint32_t kRecordKind = 138;       // u8: the state kind selecting the clean-up
constexpr uint32_t kRecordCount = 135;      // byte, copied to +136 then cleared
constexpr uint32_t kRecordPrevCount = 136;
constexpr uint32_t kRecordDone = 208;       // byte, cleared in phase 6 on state 590
constexpr uint32_t kRecordPair = 204;       // s8: 1 is cleared with +205
constexpr uint32_t kRecordByte125 = 125, kRecordByte126 = 126, kRecordByte130 = 130, kRecordByte133 = 133;

// Bytes of the AI state record reset on every change (in this order after +135).
constexpr uint32_t kResetBytes[] = {49, 132, 203, 134, 131};

// Fields of a player record and of his AI record (+0xD00).
constexpr uint32_t kPlayerFlags = 24;       // word: bits 0, 2, 8 and 10 handled here
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerState = 68;       // s16: the state code
constexpr uint32_t kPlayerScaleA = 1172, kPlayerScaleB = 1176;   // floats reset to 1
constexpr uint32_t kPlayerEvaluation = 1192;                     // float: result of ai_action_weight
constexpr uint32_t kAiHeading = 96;         // s16 in the AI record
constexpr uint32_t kAiFlag = 118;           // byte in the AI record

}  // namespace

// player_record_state_change @0C06A724: in phase 6 a change to state 590 only clears +208. Otherwise: the previous
// state code moves to +142 and the player's to +140; the accumulated turn (+20) is added to the player heading - the
// record keeps the sum at +12, the player gets it too unless +41 is 1 (then the AI record's heading); the role pose
// is updated; the latch bytes +112/+113 advance (copying the saved 52-byte block when +114 is 1, else clearing the
// vector at +232); the per-state bytes reset, the player's evaluation (+1192) is refreshed; then by kind (+138):
// 10 frees the state slots for entry code 397, 34/55/56/70 clear flags when player_test_flags_0x18 holds, 15 clears
// +133, 77/78 clear the player's flag bit 0, 5/12/59/60 clear +125/+126. Finally flag bit 2 is cleared when bits 8
// and 10 are both set.
void record_state_change(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr int16_t kPhaseSpecial = 6, kStateSpecial = 590;
    constexpr uint32_t kEntryCode = 397;
    constexpr int32_t kNoSlot = -2;
    constexpr uint32_t kFlagsBothSet = 0x500, kFlagsClearBit2 = ~4u, kFlagsClearBit0 = ~1u;

    // Four saved registers and the return address.
    GuestFrame frame(20);
    const uint32_t ai = Player(player).team();
    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kPhaseSpecial &&
        load<int16_t>(player + kPlayerState) == kStateSpecial) {
        store<uint8_t>(record + kRecordDone, 0);
        return;
    }

    store<int16_t>(record + kRecordPrevState, load<int16_t>(record + kRecordState));
    store<int16_t>(record + kRecordState, load<int16_t>(player + kPlayerState));
    store<uint8_t>(record + kRecordByte130, 0);
    const uint32_t heading = (load<uint32_t>(record + kRecordTurn) + load<uint32_t>(player + kPlayerHeading)) & 0xFFFF;
    if (load<int8_t>(record + kRecordKeepHeading) == 1) {
        store<uint32_t>(record + kRecordHeading, heading);
        store<uint32_t>(player + kPlayerHeading, load<uint16_t>(ai + kAiHeading));
    } else {
        store<uint32_t>(player + kPlayerHeading, heading);
        store<uint32_t>(record + kRecordHeading, heading);
    }
    store<uint32_t>(record + kRecordTurn, 0);
    call_game<void>(kUpdateRolePose, ai, 1u);

    if (load<int8_t>(record + kRecordLatched) == 1) store<uint8_t>(record + kRecordLatched, 0);
    if (load<int8_t>(record + kRecordLatch) == 1) {
        store<uint8_t>(record + kRecordLatch, 0);
        store<uint8_t>(record + kRecordLatched, 1);
        if (load<int8_t>(record + kRecordCopyFlag) == 1)
            copy_struct_words(record + kRecordBlock, record + kRecordSavedBlock, kRecordBlockBytes);
    } else {
        store<float>(record + kRecordVector + 8, 0.0f);
        store<float>(record + kRecordVector + 4, 0.0f);
        store<float>(record + kRecordVector, 0.0f);
        store<uint32_t>(record + kRecordVector + 12, 0);
    }

    store<int8_t>(record + kRecordPrevCount, load<int8_t>(record + kRecordCount));
    store<float>(player + kPlayerScaleB, 1.0f);
    store<float>(player + kPlayerScaleA, 1.0f);
    store<uint8_t>(record + kRecordCount, 0);
    for (const uint32_t offset : kResetBytes) store<uint8_t>(record + offset, 0);
    store<float>(player + kPlayerEvaluation, call_game<float>(kEvaluate, ai, load<uint32_t>(record + kRecordEntry)));

    switch (load<uint8_t>(record + kRecordKind)) {
        case 10:
            if (load<uint32_t>(load<uint32_t>(record + kRecordEntry)) == kEntryCode) {
                store<int32_t>(load<uint32_t>(context.address + kContextState) + kStateSlotA, kNoSlot);
                store<int32_t>(load<uint32_t>(context.address + kContextState) + kStateSlotB, kNoSlot);
            }
            break;
        case 56:
        case 55:
        case 34:
        case 70:
            if (call_game<int32_t>(kTestFlags, player) == 1) {
                store<uint8_t>(ai + kAiFlag, 0);
                if (load<int8_t>(record + kRecordPair) == 1) store<uint8_t>(record + kRecordPair, 0);
                store<uint8_t>(record + kRecordPair + 1, 0);
            }
            break;
        case 15: store<uint8_t>(record + kRecordByte133, 0); break;
        case 77:
        case 78: store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & kFlagsClearBit0); break;
        case 5:
        case 12:
        case 59:
        case 60:
            store<uint8_t>(record + kRecordByte125, 0);
            store<uint8_t>(record + kRecordByte126, 0);
            break;
        default: break;
    }

    if ((load<uint32_t>(player + kPlayerFlags) & kFlagsBothSet) == kFlagsBothSet)
        store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & kFlagsClearBit2);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06A724, player_record_state_change, game::player::record_state_change)
