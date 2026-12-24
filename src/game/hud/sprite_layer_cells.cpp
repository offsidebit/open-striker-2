// Helpers that placed or cleared a sprite at the cell of a slot. The lookup of the cell's position was taken out of the
// shipped game (0C08C54C and 0C08C550 are a bare rts, and the two words they should fill keep whatever the stack held),
// and the only caller (match_kickoff_slot_sprites) asks to clear: there is nothing to do.
#include <cstdint>

#include "abi.h"
#include "hud/functions.h"

namespace vs2::game::hud {

// hud_sprite_noop_return_layer / hud_sprite_noop_return_slot: the position lookups.
void cell_position_stub() {}

// hud_sprite_layer_free_rect / hud_sprite_layer_free_rect_slot.
void free_layer_cell(uint32_t /*slot*/) {}
void free_slot_cell(uint32_t /*slot*/) {}

// hud_sprite_layer_alloc_slot / hud_sprite_layer_alloc_pair.
void show_layer_cell(uint32_t /*slot*/, uint32_t /*show*/) {}
void show_slot_cell(uint32_t /*slot*/, uint32_t /*show*/) {}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C54C, hud_sprite_noop_return_layer, game::hud::cell_position_stub)
VS2_GAME_FUNCTION(0x0C08C550, hud_sprite_noop_return_slot, game::hud::cell_position_stub)
VS2_GAME_FUNCTION(0x0C08C554, hud_sprite_layer_free_rect, game::hud::free_layer_cell)
VS2_GAME_FUNCTION(0x0C08C58A, hud_sprite_layer_free_rect_slot, game::hud::free_slot_cell)
VS2_GAME_FUNCTION(0x0C08C646, hud_sprite_layer_alloc_slot, game::hud::show_layer_cell)
VS2_GAME_FUNCTION(0x0C08C6EA, hud_sprite_layer_alloc_pair, game::hud::show_slot_cell)
