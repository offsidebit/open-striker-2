// The global table of player records: 96 records of 44 bytes at 0C2E20A8, addressed through a table of 96
// pointers at 0C2E42A8. These functions build the table, reset every record and set a state byte on all of them.
// The match context (r14) is taken as a ContextPointer; its word at +52 points to the match record whose
// halfwords at +10..+16 these functions read and write.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordStore = 0x0C2E20A8;  // 96 player records, 44 bytes each
constexpr uint32_t kRecordSize = 44;
constexpr uint32_t kPointerTable = 0x0C2E42A8;  // 96 words: address of each record
constexpr int32_t kRecordCount = 96;
constexpr uint32_t kPointerTableBytes = 4 * kRecordCount;
constexpr uint32_t kSecondaryTable = 0x0C2E4508;  // 54 words cleared with the table
constexpr uint32_t kSecondaryTableBytes = 216;

constexpr uint32_t kRecordIndex = 0x00;  // byte: the record's own index
constexpr uint32_t kRecordState = 0x01;  // byte: state

constexpr uint32_t kContextMatch = 52;  // word in the context: the match record
constexpr uint32_t kMatchSlotPrevious = 12;  // s16 in the match record: previous slot index
constexpr uint32_t kMatchSlot = 10;          // s16: current slot index
constexpr uint32_t kMatchSlotExtra = 14;     // s16: cleared when the slot changes
constexpr uint32_t kMatchMode = 16;          // s16: match mode (1 selects the long countdown)

constexpr uint32_t kResetSlot = 0x0C091C5C;        // player_reset_slot(record)
constexpr uint32_t kInitAiSlots = 0x0C08EFD0;      // util_init_ai_slots()
constexpr uint32_t kCountdownMessage = 0x0C094474;  // match_raise_counter(target, time)
constexpr uint32_t kCountdownTarget = 0x0C2E208C;   // word: first argument of the countdown message
constexpr uint32_t kResetLayerOffsets = 0x0C0E8BA4;  // hud_reset_layer_offsets()
constexpr uint32_t kApplyStatCallbacks = 0x0C0E8BD0;  // hud_clear_layer_flags()

uint32_t match_record(ContextPointer context) { return load<uint32_t>(context.address + kContextMatch); }

}  // namespace

// ai_init_slots_thunk @0C08F016: a branch straight into util_init_ai_slots.
void init_ai_slots_thunk() { tail_call_game<void>(kInitAiSlots); }

// player_reset_all @0C091C3E: runs player_reset_slot on every record of the pointer table, in order.
void reset_all_players() {
    GuestFrame frame(12);  // two saved registers and the return address
    for (uint32_t entry = kPointerTable; entry < kPointerTable + kPointerTableBytes; entry += 4) {
        call_game<void>(kResetSlot, load<uint32_t>(entry));
    }
}

// player_init_table @0C0926A4: points every table entry at its record, numbers the record, resets it, and then
// clears the secondary table. (The original's multiply saves and restores MACL, so nothing of it is visible.)
void init_player_table() {
    GuestFrame frame(32);  // six saved registers, the return address and MACL
    for (int32_t index = 0; index < kRecordCount; ++index) {
        const uint32_t entry = kPointerTable + 4 * static_cast<uint32_t>(index);
        const uint32_t record = kRecordStore + static_cast<uint32_t>(index) * kRecordSize;
        store<uint32_t>(entry, record);
        store<uint8_t>(record + kRecordIndex, static_cast<uint8_t>(index));
        call_game<void>(kResetSlot, load<uint32_t>(entry));
    }
    for (uint32_t word = kSecondaryTable; word < kSecondaryTable + kSecondaryTableBytes; word += 4) {
        store<uint32_t>(word, 0);
    }
}

// match_set_all_players_state @0C0926FE: sets state 5 on every record (last to first); then, unless the match mode is 0, sends the
// countdown message with 180 (mode 1) or 120 as its time. Returns the message's result, or 0.
int32_t set_all_players_state(ContextPointer context) {
    constexpr uint8_t kState = 5;
    constexpr int32_t kLongCountdown = 180, kShortCountdown = 120;
    for (uint32_t entry = kPointerTable + kPointerTableBytes - 4; entry >= kPointerTable; entry -= 4) {
        store<uint8_t>(load<uint32_t>(entry) + kRecordState, kState);
    }
    if (load<int16_t>(match_record(context) + kMatchMode) == 0) return 0;
    const int32_t mode = load<int16_t>(match_record(context) + kMatchMode);
    const uint32_t target = load<uint32_t>(kCountdownTarget);
    return tail_call_game<int32_t>(kCountdownMessage, target, mode == 1 ? kLongCountdown : kShortCountdown);
}

// match_select_slot @0C09A972: selects a slot in the match record (indices of 16 and above become 0), remembering the
// previous one, then resets the HUD layer offsets and re-applies the team stat callbacks (a tail call).
void set_match_slot(uint32_t slot, ContextPointer context) {
    constexpr uint32_t kSlotLimit = 16;
    // The match record pointer is re-read before each store, as the original does.
    store<int16_t>(match_record(context) + kMatchSlotPrevious, load<int16_t>(match_record(context) + kMatchSlot));
    store<int16_t>(match_record(context) + kMatchSlot, static_cast<int16_t>(slot >= kSlotLimit ? 0 : slot));
    store<int16_t>(match_record(context) + kMatchSlotExtra, 0);
    {
        GuestFrame frame(4);  // the return address
        call_game<void>(kResetLayerOffsets);
    }
    // Callers ignore r0, which the original leaves as an incidental value of the tail callee.
    tail_call_game<void>(kApplyStatCallbacks);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08F016, ai_init_slots_thunk, game::player::init_ai_slots_thunk)
VS2_GAME_FUNCTION(0x0C091C3E, player_reset_all, game::player::reset_all_players)
VS2_GAME_FUNCTION(0x0C0926A4, player_init_table, game::player::init_player_table)
VS2_GAME_FUNCTION(0x0C0926FE, match_set_all_players_state, game::player::set_all_players_state)
VS2_GAME_FUNCTION(0x0C09A972, match_select_slot, game::player::set_match_slot)
