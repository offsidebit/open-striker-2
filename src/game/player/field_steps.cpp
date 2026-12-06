// Small steps on player record fields: moving the three words of +888 to +900, copying a pass request, counting two
// timers down, resetting the global list cursors, looking up the map cell of a position gap, a player's reach for its
// entity, and the two jump stubs to player_init_state_record.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearPassState = 0x0C0E75AC;   // player_clear_pass_state(record)
constexpr uint32_t kMapCellLookup = 0x0C0E16AA;    // map_cell_lookup_value(s16 coordinate) -> u8
constexpr uint32_t kInitStateRecord = 0x0C09CB68;  // player_init_state_record(record)

constexpr uint32_t kSlotsOld = 888, kSlotsNew = 900;  // three words each
constexpr uint32_t kSlotsBytes = 12;
constexpr int32_t kSlotEmpty = -2;

constexpr uint32_t kPassState = 13;  // u8 of the record the first word points to: non-zero when a pass is set
constexpr uint32_t kPassFirst = 28, kPassLast = 48;

constexpr uint32_t kTimerA = 12, kTimerB = 2;  // u16

constexpr uint32_t kListCursorA = 0x0C285C30, kListCursorB = 0x0C285C34;
constexpr uint32_t kListHead = 0x0C285C38, kListHeadBytes = 16;

constexpr uint32_t kCtxObjectArray = 56;  // pointer: object pointers indexed by a player's s16 +68

constexpr uint32_t kCellX = 28;      // word of the first record
constexpr uint32_t kCellOrigin = 44;  // word of the second record

}  // namespace

// player_clear_bytes_888_900 @0C102544: moves the three words at +888 to +900 and marks the ones at +888 empty (-2).
void shift_slots_888_to_900(uint32_t record) {
    for (uint32_t offset = 0;;) {
        store<uint32_t>(record + kSlotsNew + offset, load<uint32_t>(record + kSlotsOld + offset));
        const uint32_t old = record + kSlotsOld + offset;
        offset += 4;
        store<int32_t>(old, kSlotEmpty);
        if (offset >= kSlotsBytes) break;
        loop_back_edge(0x0C10254A);
    }
}

// player_copy_pass_fields_if_free @0C0E70CE: when the record `from` points to has a pass set (+13) and `to` points to
// a record too, copies the pass words +36, +28, +32, +40, +44, +48 of `from` to `to` and clears `from`'s pass state.
void copy_pass_fields(uint32_t from, uint32_t to) {
    if (load<uint8_t>(load<uint32_t>(from) + kPassState) == 0) return;
    if (load<uint32_t>(to) == 0) return;
    store<uint32_t>(to + 36, load<uint32_t>(from + 36));
    for (uint32_t offset = kPassFirst; offset <= kPassLast; offset += 4) {
        if (offset == 36) continue;
        store<uint32_t>(to + offset, load<uint32_t>(from + offset));
    }
    tail_call_game(kClearPassState, from);
}

// player_countdown_timers_12_and_2_fields @0C0BD572: counts the u16 timers at +12 and +2 down to zero.
void count_down_timers(uint32_t record) {
    if (load<uint16_t>(record + kTimerA) > 0)
        store<uint16_t>(record + kTimerA, static_cast<uint16_t>(load<uint16_t>(record + kTimerA) - 1));
    if (load<uint16_t>(record + kTimerB) > 0)
        store<uint16_t>(record + kTimerB, static_cast<uint16_t>(load<uint16_t>(record + kTimerB) - 1));
}

// player_reset_list_cursors @0C0E0620: zeroes the two list cursors and fills the four words of the list head with the
// second one (re-read for each word, as the original does).
void reset_list_cursors() {
    store<uint32_t>(kListCursorA, 0);
    store<uint32_t>(kListCursorB, 0);
    for (uint32_t word = kListHead;;) {
        store<uint32_t>(word, load<uint32_t>(kListCursorB));
        word += 4;
        if (word >= kListHead + kListHeadBytes) break;
        loop_back_edge(0x0C0E0632);
    }
}

// player_lookup_map_cell_value @0C062430: marks `out` (+1 = 1) and stores in its byte +0 the map cell value of the
// 16-bit gap between `a`'s word +28 and `b`'s word +44.
void lookup_map_cell_value(uint32_t a, uint32_t b, uint32_t out) {
    // r8, pr and one local word (holding `out`).
    const GuestFrame frame(12);
    store<uint32_t>(frame[0], out);
    const int16_t gap = static_cast<int16_t>(load<uint32_t>(a + kCellX) - load<uint32_t>(b + kCellOrigin));
    store<uint8_t>(out + 1, 1);
    const uint32_t target = load<uint32_t>(frame[0]);  // read in the call's delay slot
    const uint32_t value = call_game<uint32_t>(kMapCellLookup, static_cast<int32_t>(gap));
    store<uint8_t>(target, static_cast<uint8_t>(value));
}

// player_flag_test_table @0C0692C0: the reach of `player` for its entity (the object of its s16 +68 in the
// context's object array): out +0 is the start +1184, stepped by +1192 while below the object's +116 (at most 100
// steps) when the object's byte +24 is set; out +4 is the object's word +100, mapped through the table 0C192AF0 when
// the player's flags word +24 has bit 1.
void entity_reach_values(uint32_t out, uint32_t player, ContextPointer context) {
    constexpr uint32_t kMirrorTable = 0x0C192AF0;
    const uint32_t entity = load<uint32_t>(load<uint32_t>(context.address + kCtxObjectArray) +
                                           4 * static_cast<uint32_t>(load<int16_t>(player + 68)));
    if (load<uint8_t>(entity + 24) == 0) {
        store<float>(out, load<float>(player + 1184));
    } else {
        const float step = load<float>(player + 1192);
        float reach = load<float>(player + 1184);
        for (int32_t steps = 0; load<float>(entity + 116) > reach && steps < 100; ++steps) {
            loop_back_edge(0x0C0692E8);
            reach = reach + step;
        }
        store<float>(out, reach);
    }
    if (((load<uint32_t>(player + 24) >> 1) & 1) != 0)
        store<uint32_t>(out + 4, load<uint32_t>(kMirrorTable + 4 * load<uint32_t>(entity + 100)));
    else
        store<uint32_t>(out + 4, load<uint32_t>(entity + 100));
}

// player_init_state_record_thunk @0C09CA0C and player_init_state_record_thunk_b @0C09CAE0: jumps to
// player_init_state_record.
void init_state_record_thunk(uint32_t record) { tail_call_game(kInitStateRecord, record); }

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C102544, player_clear_bytes_888_900, game::player::shift_slots_888_to_900)
VS2_GAME_FUNCTION(0x0C0E70CE, player_copy_pass_fields_if_free, game::player::copy_pass_fields)
VS2_GAME_FUNCTION(0x0C0BD572, player_countdown_timers_12_and_2_fields, game::player::count_down_timers)
VS2_GAME_FUNCTION(0x0C0E0620, player_reset_list_cursors, game::player::reset_list_cursors)
VS2_GAME_FUNCTION(0x0C062430, player_lookup_map_cell_value, game::player::lookup_map_cell_value)
VS2_GAME_FUNCTION(0x0C0692C0, player_flag_test_table, game::player::entity_reach_values)
VS2_GAME_FUNCTION(0x0C09CA0C, player_init_state_record_thunk, game::player::init_state_record_thunk)
VS2_GAME_FUNCTION(0x0C09CAE0, player_init_state_record_thunk_b, game::player::init_state_record_thunk)
