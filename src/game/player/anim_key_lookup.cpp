// Finding the current key of a player's animation: the first, second and third animation of a record, and the random
// pick of the first key.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTypePriority = 0x0C0688BC;     // ai_type_priority(unused, record, mode) -> key count
constexpr uint32_t kAdvanceKeys = 0x0C0EF0CE;      // player_anim_advance_keys(player, cursor*, count)

constexpr uint32_t kKeyTable = 4;    // word in an animation owner record: address of its key table

}  // namespace

// The keyframe of an animation that is current at the player's frame: starts from entry `entry` of the record's
// key table ([record+4]), lets ai_type_priority (with `mode`) say how many keys there are, and steps forward with
// player_anim_advance_keys. `passthrough` is only handed on to ai_type_priority.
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

// The current key of the record's fifth, sixth and seventh animation (entries 4 to 6, modes 4, 7 and 8).
uint32_t player_anim_key_4(uint32_t passthrough, uint32_t player, uint32_t record) {
    return find_key(passthrough, player, record, 4, 4);
}
uint32_t player_anim_key_5(uint32_t passthrough, uint32_t player, uint32_t record) {
    return find_key(passthrough, player, record, 5, 7);
}
uint32_t player_anim_key_6(uint32_t passthrough, uint32_t player, uint32_t record) {
    return find_key(passthrough, player, record, 6, 8);
}

// player_anim_kind_dispatch @0C0ED7DE: the first key of the record's sixth animation, or one of the four keys after
// it for the AI action codes 97 to 100.
uint32_t player_anim_key_5_by_action(uint32_t ai, uint32_t /*player*/, uint32_t record) {
    constexpr uint32_t kAiAction = 0xC7;  // u8
    constexpr uint32_t kEntry = 5, kFirstAction = 97, kLastAction = 100, kKeySize = 0x3C;
    const uint32_t key = load<uint32_t>(load<uint32_t>(record + kKeyTable) + 4 * kEntry);
    const uint32_t action = load<uint8_t>(ai + kAiAction);
    return action >= kFirstAction && action <= kLastAction ? key + kKeySize * (action - kFirstAction + 1) : key;
}

// The current key of the record's second animation (entry 1, mode 1), started one or two whole animations on (key
// count x 0x3C bytes) for the AI action codes 105 and 106.
uint32_t player_anim_seek_entry1_mode1(uint32_t ai, uint32_t player, uint32_t record) {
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
uint32_t player_anim_pick_random_first_or_next_two(uint32_t /*unused*/, uint32_t player, uint32_t record,
                                                   ContextPointer context) {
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

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0ED786, player_anim_find_key, game::player::player_anim_find_key)
VS2_GAME_FUNCTION(0x0C0ED7B2, player_anim_find_key_for_contact, game::player::player_anim_find_key)
VS2_GAME_FUNCTION(0x0C0ED86A, player_anim_key_2, game::player::player_anim_key_2)
VS2_GAME_FUNCTION(0x0C0EE72A, player_anim_seek_entry1_mode1, game::player::player_anim_seek_entry1_mode1)
VS2_GAME_FUNCTION(0x0C0EDBE4, player_anim_pick_random_first_or_next_two,
                  game::player::player_anim_pick_random_first_or_next_two)
VS2_GAME_FUNCTION(0x0C0ED896, player_anim_advance_mode_4, game::player::player_anim_key_4)
VS2_GAME_FUNCTION(0x0C0ED8C2, player_anim_advance_mode_7, game::player::player_anim_key_5)
VS2_GAME_FUNCTION(0x0C0ED8EE, player_anim_advance_mode_8, game::player::player_anim_key_6)
VS2_GAME_FUNCTION(0x0C0ED7DE, player_anim_kind_dispatch, game::player::player_anim_key_5_by_action)
