// Entering player states and small state helpers: setting the state byte, clearing the flag block, and the entry
// functions that clear flags and then switch state. Where r14 is read it is a ContextPointer whose fields are named by
// offset only.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFlushDirtyStateFunction = 0x0C114502;  // gfx_flush_dirty_state
constexpr uint32_t kResetTurnStateFunction = 0x0C0793BC;   // player_reset_turn_state
constexpr uint32_t kClearFlagsFunction = 0x0C076FE4;       // player_clear_flags
constexpr uint32_t kSetStateFunction = 0x0C076ED4;         // player_set_state
constexpr uint32_t kSideClassFunction = 0x0C0655A4;        // player_side_class
constexpr uint32_t kTypeTraitTable = 0x0C12BF13;           // one byte per 4: low three bits are a trait code
constexpr uint32_t kStateByte = 0xB0;                      // the player's state byte

// 16-bit value that a few state entries store at +0x60: the context's +0x18 record's signed 16-bit word at +0x3C,
// offset by 0x8000.
uint32_t heading_word(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 24);
    return (static_cast<uint32_t>(load<int16_t>(record + 60)) + 32768u) & 0xFFFF;
}

}  // namespace

// Sets the player's state byte (+0xB0) and then flushes the dirty graphics state.
void set_state(uint32_t player, uint32_t state) {
    store<uint8_t>(player + kStateByte, static_cast<uint8_t>(state));
    tail_call_game<void>(kFlushDirtyStateFunction, player);
}

// Clears the player's flag bytes (+0x5C..+0x66) and timers (+0x68..+0x9C), then the turn accumulators.
void clear_flags(uint32_t player) {
    store<uint8_t>(player + 93, 0);
    store<uint8_t>(player + 94, 0);
    store<uint8_t>(player + 92, 0);
    store<uint8_t>(player + 102, 0);
    store<uint8_t>(player + 95, 0);
    store<float>(player + 156, 0.0f);
    store<float>(player + 104, 0.0f);
    store<float>(player + 148, 0.0f);
    store<float>(player + 152, 0.0f);
    store<float>(player + 144, 0.0f);
    tail_call_game<void>(kResetTurnStateFunction, player);
}

// State 5 entry: clear flags, store the heading word at +0x60, set the state.
void enter_state_5(uint32_t player, ContextPointer context) {
    {
        const GuestFrame frame(8);  // saved r13 and the return address
        call_game<void>(kClearFlagsFunction, player);
    }
    store<uint32_t>(player + 96, heading_word(context));
    tail_call_game<void>(kSetStateFunction, player, 5u);
}

// State 7 entry: as state 5.
void enter_state_7(uint32_t player, ContextPointer context) {
    {
        const GuestFrame frame(8);  // saved r13 and the return address
        call_game<void>(kClearFlagsFunction, player);
    }
    store<uint32_t>(player + 96, heading_word(context));
    tail_call_game<void>(kSetStateFunction, player, 7u);
}

// State 6 entry: clear flags and set the state. The original keeps the player pushed across the clearing call.
void enter_state_6(uint32_t player) {
    {
        const GuestFrame frame(4);  // the saved return address
        const PushedWords pushedPlayer{player};
        call_game<void>(kClearFlagsFunction, player);
    }
    tail_call_game<void>(kSetStateFunction, player, 6u);
}

// State 8 entry: clear flags and set the state. The original keeps the player pushed across the clearing call.
void enter_state_8(uint32_t player) {
    {
        const GuestFrame frame(4);  // the saved return address
        const PushedWords pushedPlayer{player};
        call_game<void>(kClearFlagsFunction, player);
    }
    tail_call_game<void>(kSetStateFunction, player, 8u);
}

// State 3 or 4 entry: clear flags; state 3 when the record's word +0x78 is set and its float at +0x20 is not above 0
// (the heading word at +0x60 is then left alone), else state 4 with the heading word stored.
void enter_state_3_or_4(uint32_t player, ContextPointer context) {
    {
        const GuestFrame frame(8);  // saved r13 and the return address
        call_game<void>(kClearFlagsFunction, player);
    }
    const uint32_t record = load<uint32_t>(context.address + 24);
    uint32_t state = 4;
    if (load<uint32_t>(load<uint32_t>(record) + 120) != 0 && !(load<float>(record + 32) > 0.0f)) {
        state = 3;
    } else {
        store<uint32_t>(player + 96, heading_word(context));
    }
    tail_call_game<void>(kSetStateFunction, player, state);
}

// For the first 22 players of the context's table (+0xC4): clears bytes +0x2F4 and +0x29D of the record each points
// to at +0xD00. Then sets the word at +0x4C of the context's +8 record to -2 (the value other code treats as unset).
void clear_player_flags(ContextPointer context) {
    for (uint32_t i = 0; i < 22; ++i) {
        const uint32_t team = Player(load<uint32_t>(context.address + 196 + 4 * i)).team();
        store<uint8_t>(team + 628 + 128, 0);
        store<uint8_t>(team + 628 + 41, 0);
    }
    store<uint32_t>(load<uint32_t>(context.address + 8) + 76, 0xFFFFFFFEu);
}

// Time field of the entry the lookup finds for the two arguments: the u16 at +4, as a float.
float entry_time(uint32_t first, uint32_t second) {
    GuestFrame frame(4);  // the saved return address
    const uint32_t entry = call_game<uint32_t>(refs::kEntryLookup, first, second);
    return static_cast<float>(load<uint16_t>(entry + 4));
}

// Map cell value for the 16-bit difference of two fields (a +0x1C, b +0x28); also stores a 1 at out[1] and the cell
// value at out[0].
void cell_difference(uint32_t a, uint32_t b, uint32_t out) {
    GuestFrame frame(12);  // saved r8 and pr, one local
    constexpr uint32_t kMapCellLookupFunction = 0x0C0E16AA;
    const uint32_t difference = static_cast<uint32_t>(
        static_cast<int32_t>(static_cast<int16_t>(load<uint32_t>(a + 28) - load<uint32_t>(b + 40))));
    store<uint8_t>(out + 1, 1);
    store<uint8_t>(out, static_cast<uint8_t>(call_game<uint32_t>(kMapCellLookupFunction, difference)));
}

// Whether the object type of the entry for `id` (table at the context's +0x38) has trait 1 in the type trait table,
// or the id is 59 or 60.
uint32_t has_trait_one(uint32_t id, ContextPointer context) {
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) + id * 4);
    const uint32_t type = load<uint8_t>(entry + 17);
    if ((static_cast<uint32_t>(load<int8_t>(kTypeTraitTable + type * 4)) & 7) == 1) return 1;
    return (id == 59 || id == 60) ? 1 : 0;
}

// Picks an action code for a player: 49 unless the +8 record's word +0x78 is -2; then 125 when the side class is
// 0x55 and the id check passes, else 96.
int32_t pick_action_code(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(12);  // saved pr, two locals
    if (load<int32_t>(load<uint32_t>(context.address + 8) + 120) != -2) return 49;
    const int32_t sideClass = static_cast<int8_t>(call_game<uint32_t>(kSideClassFunction, player, other));
    if (sideClass == 85) {
        const uint32_t id = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(other + 68)));
        if (has_trait_one(id, context) != 0) return 125;
    }
    return 96;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C076ED4, player_set_state, game::player::set_state)
VS2_GAME_FUNCTION(0x0C076FE4, player_clear_flags, game::player::clear_flags)
VS2_GAME_FUNCTION(0x0C07808C, player_enter_state_5, game::player::enter_state_5)
VS2_GAME_FUNCTION(0x0C0781F6, player_enter_state_7, game::player::enter_state_7)
VS2_GAME_FUNCTION(0x0C0780D2, player_enter_state_6, game::player::enter_state_6)
VS2_GAME_FUNCTION(0x0C077FDA, player_enter_state_3_or_4, game::player::enter_state_3_or_4)
VS2_GAME_FUNCTION(0x0C06F712, ai_clear_player_flags, game::player::clear_player_flags)
VS2_GAME_FUNCTION(0x0C068698, ai_entry_time_float, game::player::entry_time)
VS2_GAME_FUNCTION(0x0C062478, ai_cell_value_for_difference, game::player::cell_difference)
VS2_GAME_FUNCTION(0x0C0657A6, ai_type_has_trait_one, game::player::has_trait_one)
VS2_GAME_FUNCTION(0x0C064FE6, ai_pick_action_code, game::player::pick_action_code)
VS2_GAME_FUNCTION(0x0C0782F2, player_enter_state_8, game::player::enter_state_8)
