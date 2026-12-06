// Small setters of the AI choice records: the choice slot (a table pointer at +8 and a cleared index byte at +12),
// its initial table by the slot's side byte and the sign of a control-record float, and two field stores of the AI
// records.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotTable = 8;   // word: the choice table the slot reads
constexpr uint32_t kSlotIndex = 12;  // u8: position in that table

// The four choice tables: by the slot's side byte (+0) and whether the control record's float +32 is positive.
constexpr uint32_t kTableSide0Positive = 0x0C12CFB8, kTableSide0Other = 0x0C12CFD0;
constexpr uint32_t kTableSide1Positive = 0x0C12CFE8, kTableSide1Other = 0x0C12D000;

// The shared tail at 0C07F22C (ai_clear_choice_slot): the table word, then the index byte.
void set_slot_table(uint32_t slot, uint32_t table) {
    store<uint32_t>(slot + kSlotTable, table);
    store<uint8_t>(slot + kSlotIndex, 0);
}

}  // namespace

// Points the choice slot `slot` at `table` (+8) and rewinds it (+12 = 0).
void clear_choice_slot(uint32_t slot, uint32_t table) { set_slot_table(slot, table); }

// Gives the choice slot `slot` its first table when the team of its side byte (+0, an index into the context's team
// pointers +76) has a non-zero word +120: one of four tables by the side byte (zero or not) and by whether the
// control record's (context +24) float +32 is greater than 0. The original branches back into ai_clear_choice_slot
// (a backward branch, so the loop safe point is kept).
void init_choice_entry_table(uint32_t slot, ContextPointer context) {
    constexpr uint32_t kCtxControl = 24, kControlFloat = 32, kCtxTeams = 76, kTeamWord = 120;
    constexpr uint32_t kClearSlot = 0x0C07F22C;
    const float level = load<float>(load<uint32_t>(context.address + kCtxControl) + kControlFloat);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * load<uint8_t>(slot));
    if (load<uint32_t>(team + kTeamWord) == 0) return;
    const bool positive = level > 0.0f;
    uint32_t table;
    if (load<uint8_t>(slot) == 0)
        table = positive ? kTableSide0Positive : kTableSide0Other;
    else
        table = positive ? kTableSide1Positive : kTableSide1Other;
    loop_back_edge(kClearSlot);
    set_slot_table(slot, table);
}

// Copies the options record's (context +12) byte +13 into the byte at `record` and clears its word +4.
void copy_byte_13_and_clear(uint32_t record, ContextPointer context) {
    constexpr uint32_t kCtxOptions = 12, kOptionsByte = 13;
    const uint8_t value = load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsByte);
    store<uint8_t>(record, value);
    store<uint32_t>(record + 4, 0);
}

// Rounds the angle word +8 of `source` a sixteenth of a turn away from zero, cut to the eighth-turn step (0xE000)
// and stored as the AI record's (player +3328) word +52; then sets the AI record's byte +101.
void store_rounded_angle(uint32_t source, uint32_t player) {
    constexpr uint32_t kPlayerAi = 3328, kAiAngle = 52, kAiFlag = 101;
    constexpr uint32_t kSixteenthTurn = 4096, kStepMask = 57344;
    const int32_t angle = load<int32_t>(source + 8);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t nudge = angle >= 0 ? kSixteenthTurn : static_cast<uint32_t>(-static_cast<int32_t>(kSixteenthTurn));
    store<uint32_t>(ai + kAiAngle, (nudge + static_cast<uint32_t>(angle)) & kStepMask & 0xFFFF);
    store<uint8_t>(ai + kAiFlag, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07F22C, ai_clear_choice_slot, game::player::clear_choice_slot)
VS2_GAME_FUNCTION(0x0C07F5DA, ai_init_choice_entry_table, game::player::init_choice_entry_table)
VS2_GAME_FUNCTION(0x0C07BE18, ai_copy_byte_13_and_clear, game::player::copy_byte_13_and_clear)
VS2_GAME_FUNCTION(0x0C07EF28, ai_store_rounded_angle, game::player::store_rounded_angle)
