// Small helpers of the player states: clearing the flag block, the entry time, a map cell difference, a type trait and
// the choice of an action code. Where r14 is read it is a ContextPointer whose fields are named by offset only.
#include "abi.h"
#include "camera/camera_record.h"
#include "gfx/functions.h"
#include "guest.h"
#include "match/functions.h"
#include "player/action_word.h"
#include "player/functions.h"
#include "player/player.h"
#include "sound/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTypeTraitTable = 0x0C12BF13;           // one byte per 4: low three bits are a trait code

}  // namespace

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
    const uint32_t entry = call::snd_object_update(first, second);
    return static_cast<float>(load<uint16_t>(entry + 4));
}

// Map cell value for the 16-bit difference of two fields (a +0x1C, b +0x28); fills the choice with it and
// half 1.
void cell_difference(uint32_t a, uint32_t b, ActionChoice& out) {
    const uint32_t difference = static_cast<uint32_t>(
        static_cast<int32_t>(static_cast<int16_t>(load<uint32_t>(a + 28) - load<uint32_t>(b + 40))));
    out.half = 1;
    out.zone = static_cast<int8_t>(call::map_cell_lookup_value(difference));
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
    if (load<int32_t>(load<uint32_t>(context.address + 8) + 120) != -2) return 49;
    const int32_t sideClass = static_cast<int8_t>(static_cast<uint32_t>(call::player_side_class(player, other)));
    if (sideClass == 85) {
        const uint32_t id = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(other + 68)));
        if (has_trait_one(id, context) != 0) return 125;
    }
    return 96;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06F712, ai_clear_player_flags, game::player::clear_player_flags)
VS2_GAME_FUNCTION(0x0C068698, ai_entry_time_float, game::player::entry_time)
VS2_GAME_FUNCTION(0x0C062478, ai_cell_value_for_difference, game::player::cell_difference)
VS2_GAME_FUNCTION(0x0C0657A6, ai_type_has_trait_one, game::player::has_trait_one)
VS2_GAME_FUNCTION(0x0C064FE6, ai_pick_action_code, game::player::pick_action_code)
