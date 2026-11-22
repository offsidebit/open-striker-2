// The reset an AI state record goes through when its player enters a new state: optional clearing of the latched
// blocks, a check of the player's timing value against the state's frame count, and a long list of per-state bytes
// returned to their defaults. Most record fields are only known by offset. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearStateBlock = 0x0C0657DC;   // player_clear_state_block(block): zeroes 13 words
constexpr uint32_t kSetTimingValue = 0x0C0DAE38;    // player_set_value_4a4_clear_flag_100(player, value)
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;   // ai_release_mode_flag(player, reload)
constexpr uint32_t kUpdateActionState = 0x0C0E77E4; // player_update_action_latch(ai)

constexpr uint32_t kTimingTable = 0x0C1A092C;       // word per state code: record whose first u16 is a frame count
constexpr uint32_t kTypeTraitTable = 0x0C12BF13;    // one byte per 4, indexed by the record's kind; bit 0x20 tested
constexpr uint32_t kDefaultBlock = 0x0C12BE50;      // 16 bytes copied to the record's block at +208

// Fields of the AI state record.
constexpr uint32_t kRecordDescriptor = 0;   // word: descriptor; its byte +25 bit 0x20 and its byte +19 are tested
constexpr uint32_t kRecordTurn = 20;        // word
constexpr uint32_t kRecordGate = 40;        // s8: 1 keeps +199
constexpr uint32_t kRecordKeepHeading = 41; // byte
constexpr uint32_t kRecordArmed = 48;       // byte, set to 1 when the action state is updated
constexpr uint32_t kRecordHeading = 56;     // word: the player's heading at entry
constexpr uint32_t kRecordTimer = 60;       // word
constexpr uint32_t kRecordTarget = 64;      // word copied from the AI record's +84
constexpr uint32_t kRecordSlot = 76;        // word, -1 for none
constexpr uint32_t kRecordLatch = 112, kRecordLatched = 113, kRecordCopyFlag = 114;   // s8 flags
constexpr uint32_t kRecordHold = 133;       // s8: cleared unless the descriptor type is 4
constexpr uint32_t kRecordKind = 138;       // u8
constexpr uint32_t kRecordCopy197 = 197;    // byte: copy of the AI record's +24
constexpr uint32_t kRecordByte199 = 199;
constexpr uint32_t kRecordBlock = 208;      // 16 bytes; its first byte is tested before the copy
constexpr uint32_t kRecordBlockBytes = 16;
constexpr uint32_t kRecordLatchBlock = 224, kRecordSavedBlock = 276;   // 13-word blocks

// Fields of a player record and of his AI record (+0xD00).
constexpr uint32_t kPlayerFlags = 24;       // word: bits 8 (0x100), 10 (0x400), 11 (0x800) handled here
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerState = 68;       // s16: state code
constexpr uint32_t kPlayerTimingLimit = 1184, kPlayerTiming = 1188, kPlayerEvaluation = 1192;   // floats
constexpr uint32_t kAiFlags = 24;           // byte
constexpr uint32_t kAiTarget = 84;          // word
constexpr uint32_t kAiByte100 = 100;        // s8: 1 is cleared
constexpr uint32_t kAiMode = 208, kAiSavedMode = 210;   // bytes

// The frame count of the player's current state (u16 read through the state's timing record), as a float.
float state_frame_count(uint32_t player) {
    const int32_t state = load<int16_t>(player + kPlayerState);
    const uint32_t timing = load<uint32_t>(kTimingTable + 4 * static_cast<uint32_t>(state));
    return static_cast<float>(static_cast<int32_t>(load<uint16_t>(timing)));
}

}  // namespace

// ai_reset_on_state_entry @0C070378: `entry` 1 first clears the latch flags and the latched block. When the record's block flag
// (+208) is 1: the player's timing value (+1188) is set to the state's frame count if it differs, flag 0x100 is set
// for descriptors with bit 0x20 (+25), and flags 0x400/0x800 are dropped once the frame count minus the evaluation
// exceeds the timing limit. Then: the mode flag is released unless the kind's trait has bit 0x20 or the state is 506,
// a set of record bytes and words get their defaults (the block at +208 from 0C12BE50), entries 0 and 1 record the
// player's heading and the AI target, entries other than 2 without a latch re-arm the action state, and a pending
// latch (+112) clears both 13-word blocks.
void reset_on_state_entry(uint32_t record, uint32_t player, uint32_t entry) {
    constexpr uint8_t kEntryFresh = 1, kEntryKeep = 2;
    constexpr uint32_t kDescriptorTraits = 25, kDescriptorType = 19;
    constexpr uint8_t kTraitWide = 0x20, kTypeSpecial = 4;
    constexpr int16_t kStateNoRelease = 506;
    constexpr uint32_t kFlagTiming = 0x100, kClearFlag400 = 0xFFFFFBFF, kClearFlag800 = 0xFFFFF7FF;

    // Six saved registers, the return address and one word (the timing table address).
    GuestFrame frame(32);
    const uint32_t ai = Player(player).team();
    const uint8_t entry_kind = static_cast<uint8_t>(entry);
    if (entry_kind == kEntryFresh) {
        store<uint8_t>(record + kRecordCopyFlag, 0);
        store<uint8_t>(record + kRecordLatched, 0);
        store<uint8_t>(record + kRecordLatch, 0);
        call_game<void>(kClearStateBlock, record + kRecordLatchBlock);
    }

    if (load<uint8_t>(record + kRecordBlock) == 1) {
        store<uint32_t>(frame[0], kTimingTable);
        if (load<float>(player + kPlayerTiming) != state_frame_count(player))
            call_game<void>(kSetTimingValue, player, state_frame_count(player));
        const uint32_t descriptor = load<uint32_t>(record + kRecordDescriptor);
        if ((load<int8_t>(descriptor + kDescriptorTraits) & kTraitWide) != 0 &&
            ((load<uint32_t>(player + kPlayerFlags) >> 8) & 1) == 0)
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagTiming);
        const float remaining = state_frame_count(player) - load<float>(player + kPlayerEvaluation);
        if (remaining > load<float>(player + kPlayerTimingLimit) &&
            ((load<uint32_t>(player + kPlayerFlags) >> 10) & 1) == 1) {
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & kClearFlag400);
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & kClearFlag800);
        }
    }

    const uint32_t kind = load<uint8_t>(record + kRecordKind);
    if ((load<int8_t>(kTypeTraitTable + 4 * kind) & kTraitWide) == 0 &&
        load<int16_t>(player + kPlayerState) != kStateNoRelease)
        call_game<void>(kReleaseModeFlag, player, 0u);
    if (load<int8_t>(ai + kAiByte100) == 1) store<uint8_t>(ai + kAiByte100, 0);

    // Per-state bytes back to their defaults (meanings not established), in the original's order.
    store<int8_t>(record + kRecordCopy197, load<int8_t>(ai + kAiFlags));
    store<uint8_t>(record + 80, 0);
    store<uint8_t>(record + 82, 2);
    store<uint8_t>(record + 83, 0);
    store<uint8_t>(record + 84, 0);
    store<uint8_t>(record + 85, 0);
    store<int32_t>(record + kRecordSlot, -1);
    store<uint8_t>(record + 86, 0);
    store<uint32_t>(record + kRecordTimer, 0);
    copy_struct_words(record + kRecordBlock, kDefaultBlock, kRecordBlockBytes);
    store<uint32_t>(record + kRecordTurn, 0);
    store<uint8_t>(record + kRecordKeepHeading, 0);
    store<uint8_t>(record + 87, 0);
    store<uint8_t>(record + 88, 0);
    store<uint8_t>(record + 49, 0);

    if (entry_kind == 0 || entry_kind == kEntryFresh) {
        store<uint32_t>(record + kRecordHeading, load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
        store<uint32_t>(record + kRecordTarget, load<uint32_t>(ai + kAiTarget));
    }
    if (entry_kind != kEntryKeep && load<int8_t>(record + kRecordLatched) == 0) {
        store<int8_t>(ai + kAiMode, load<int8_t>(ai + kAiSavedMode));
        store<uint8_t>(record + kRecordArmed, 1);
        call_game<void>(kUpdateActionState, ai);
    }
    if (load<int8_t>(record + kRecordGate) != 1) store<uint8_t>(record + kRecordByte199, 0);
    if (load<int8_t>(record + kRecordHold) == 1 &&
        load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorType) != kTypeSpecial)
        store<uint8_t>(record + kRecordHold, 0);
    if (load<int8_t>(record + kRecordLatch) == 1) {
        store<uint8_t>(record + kRecordLatch, 0);
        store<uint8_t>(record + kRecordCopyFlag, 0);
        call_game<void>(kClearStateBlock, record + kRecordLatchBlock);
        call_game<void>(kClearStateBlock, record + kRecordSavedBlock);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C070378, ai_reset_on_state_entry, game::player::reset_on_state_entry)
