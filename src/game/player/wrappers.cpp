// Small player helpers: map-cell lookups relative to a record, keyframe seeking, target selection and the event-list
// resets.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCellLookupValue = 0x0C0E16AA;  // map_cell_lookup_value(coordinate)
constexpr uint32_t kCellLookupPair = 0x0C0E1684;   // map_cell_lookup_pair(coordinate, out_a, out_b)
constexpr uint32_t kTypePriority = 0x0C0688BC;     // ai_type_priority(unused, record, mode) -> key count
constexpr uint32_t kAdvanceKeys = 0x0C0EF0CE;      // player_anim_advance_keys(player, cursor*, count)
constexpr uint32_t kPickPairBest = 0x0C0E41D4;     // player_pick_pair_best(candidate, current) -> preferred one

constexpr uint32_t kKeyTable = 4;    // word in an animation owner record: address of its key table
constexpr uint32_t kCellOrigin = 0x2C;  // word in the record: the origin the 16-bit cell coordinate is taken from

// The coordinate relative to the record's origin, truncated to 16 bits and sign-extended, as the cell lookups take it.
int32_t relative_coordinate(uint32_t record, uint32_t coordinate) {
    return static_cast<int16_t>(coordinate - load<uint32_t>(record + kCellOrigin));
}

}  // namespace

// map_cell_lookup_value at `coordinate` relative to the record's origin (+0x2C). A tail jump in the original.
int32_t player_zone_value_rel(uint32_t record, uint32_t coordinate) {
    return tail_call_game<int32_t>(kCellLookupValue, relative_coordinate(record, coordinate), coordinate);
}

// map_cell_lookup_pair at `coordinate` relative to the record's origin, writing through the two pointers. A tail
// jump in the original (which leaves the second pointer in the fourth argument register as well).
int32_t player_zone_pair_rel(uint32_t record, uint32_t coordinate, uint32_t outA, uint32_t outB) {
    return tail_call_game<int32_t>(kCellLookupPair, relative_coordinate(record, coordinate), outA, outB, outB);
}

// The keyframe of an animation that is current at the player's frame: starts from entry `entry` of the record's
// key table ([record+4]), lets sub_0c0688bc (with `mode`) say how many keys there are, and steps forward with
// player_anim_advance_keys. `passthrough` is only handed on to sub_0c0688bc.
static uint32_t find_key(uint32_t passthrough, uint32_t player, uint32_t record, uint32_t entry, uint32_t mode) {
    constexpr uint32_t kFrameBytes = 16;  // pr and 12 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t cursor = frame[0];
    store<uint32_t>(frame[8], player);
    store<uint32_t>(frame[4], record);
    store<uint32_t>(cursor, load<uint32_t>(load<uint32_t>(record + kKeyTable) + 4 * entry));
    const int32_t count = call_game<int32_t>(kTypePriority, passthrough, load<uint32_t>(frame[4]), mode);
    call_game<void>(kAdvanceKeys, load<uint32_t>(frame[8]), cursor, count);
    return load<uint32_t>(cursor);
}

// The current key of the record's first animation (entry 0, mode 0).
uint32_t player_anim_find_key(uint32_t passthrough, uint32_t player, uint32_t record) {
    return find_key(passthrough, player, record, 0, 0);
}

// The current key of the record's third animation (entry 2, mode 2).
uint32_t player_anim_key_2(uint32_t passthrough, uint32_t player, uint32_t record) {
    return find_key(passthrough, player, record, 2, 2);
}

// The current key of the record's second animation (entry 1, mode 1), started one or two whole animations on (key
// count x 0x3C bytes) for the AI action codes 105 and 106.
uint32_t player_anim_seek_b(uint32_t ai, uint32_t player, uint32_t record) {
    constexpr uint32_t kAiAction = 0xC7;  // u8
    constexpr uint8_t kActionOne = 105, kActionTwo = 106;
    constexpr uint32_t kKeySize = 0x3C;
    constexpr uint32_t kFrameBytes = 24;  // pr, macl and 16 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t cursor = frame[0];
    store<uint32_t>(frame[4], ai);
    store<uint32_t>(frame[12], player);
    store<uint32_t>(frame[8], record);
    store<uint32_t>(cursor, load<uint32_t>(load<uint32_t>(record + kKeyTable) + 4));
    const uint32_t count = call_game<uint32_t>(kTypePriority, load<uint32_t>(frame[4]), load<uint32_t>(frame[8]), 1u);
    const uint8_t action = load<uint8_t>(load<uint32_t>(frame[4]) + kAiAction);
    const uint32_t skipped = action == kActionOne ? 1u : action == kActionTwo ? 2u : 0u;
    store<uint32_t>(cursor, load<uint32_t>(cursor) + kKeySize * (skipped * count));
    call_game<void>(kAdvanceKeys, load<uint32_t>(frame[12]), cursor, count);
    return load<uint32_t>(cursor);
}

// The first key of the record's first animation, or one of the two following key records picked at random (one in
// five each), for an AI whose counter +0x4C is above 60 while the word at [context+0x34]+0x20 is below 120 and
// the context object's +0x4C is clear. The first argument is not used.
uint32_t player_anim_pick_random_b(uint32_t /*unused*/, uint32_t player, uint32_t record, ContextPointer context) {
    constexpr uint32_t kContextClock = 0x34, kClockTicks = 0x20;
    constexpr int32_t kClockLimit = 120;
    constexpr uint32_t kContextObject = 0x18, kObjectBlock = 0x4C;
    constexpr uint32_t kAiCounter = 0x4C;
    constexpr int32_t kCounterMin = 60;
    constexpr float kChoices = 5.0f;
    constexpr uint32_t kKeySize = 0x3C;
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    const uint32_t base = load<uint32_t>(load<uint32_t>(record + kKeyTable));
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    if (static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextClock) + kClockTicks)) >=
        kClockLimit) {
        return base;
    }
    if (load<uint32_t>(load<uint32_t>(context.address + kContextObject) + kObjectBlock) != 0) return base;
    if (static_cast<int32_t>(load<uint32_t>(ai + kAiCounter)) <= kCounterMin) return base;
    const GuestFrame frame(kFrameBytes);
    const uint32_t choice = op_ftrc(call_game<float>(refs::kRandomAbs, ai) * kChoices);
    if (choice == 0) return base + kKeySize;
    if (choice == 1) return base + 2 * kKeySize;
    return base;
}

// Stores `candidate` as the AI's target (+0xE0) when there is none (-2) or sub_0c0e41d4 prefers it to the current one.
void player_set_target_if_free(uint32_t ai, uint32_t candidate) {
    constexpr uint32_t kAiTarget = 0xE0;
    constexpr uint32_t kNoTarget = 0xFFFFFFFE;  // -2
    constexpr uint32_t kFrameBytes = 12;        // r12, r13 and pr
    if (load<uint32_t>(ai + kAiTarget) != kNoTarget) {
        const GuestFrame frame(kFrameBytes);
        if (call_game<uint32_t>(kPickPairBest, candidate, load<uint32_t>(ai + kAiTarget)) != candidate) return;
    }
    store<uint32_t>(ai + kAiTarget, candidate);
}

// Empties player event list B (its byte count).
void player_event_queue_clear() { store<uint8_t>(kEventListB, 0); }

// Empties player event list A (its byte count).
void player_event_queue2_clear() { store<uint8_t>(kEventListA, 0); }

// Stores the two words at `out`.
void player_store_pair(uint32_t out, uint32_t first, uint32_t second) {
    store<uint32_t>(out, first);
    store<uint32_t>(out + 4, second);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E6E88, player_zone_value_rel, game::player::player_zone_value_rel)
VS2_GAME_FUNCTION(0x0C0E6E9E, player_zone_pair_rel, game::player::player_zone_pair_rel)
VS2_GAME_FUNCTION(0x0C0ED786, player_anim_find_key, game::player::player_anim_find_key)
VS2_GAME_FUNCTION(0x0C0ED7B2, player_anim_find_key_b, game::player::player_anim_find_key)
VS2_GAME_FUNCTION(0x0C0ED86A, player_anim_key_2, game::player::player_anim_key_2)
VS2_GAME_FUNCTION(0x0C0EE72A, player_anim_seek_b, game::player::player_anim_seek_b)
VS2_GAME_FUNCTION(0x0C0EDBE4, player_anim_pick_random_b, game::player::player_anim_pick_random_b)
VS2_GAME_FUNCTION(0x0C0E4C18, player_set_target_if_free, game::player::player_set_target_if_free)
VS2_GAME_FUNCTION(0x0C102962, player_event_queue_clear, game::player::player_event_queue_clear)
VS2_GAME_FUNCTION(0x0C104CB8, player_event_queue2_clear, game::player::player_event_queue2_clear)
VS2_GAME_FUNCTION(0x0C10413A, player_store_pair, game::player::player_store_pair)
