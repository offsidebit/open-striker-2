// Sprite-layer helpers that place or clear sprite frame 1 at a cell position. The position comes from a lookup
// routine that was stubbed out in the shipped game (0C08C54C / 0C08C550: a bare rts that never writes the two
// words it is given the address of), so the helpers read whatever their stack frame held - the depths below are the
// original's, which keeps those reads the same.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kLayerCellPosition = 0x0C08C54C;   // hud_sprite_noop_return_layer(slot, &x, &y): stub
constexpr uint32_t kSlotCellPosition = 0x0C08C550;    // hud_sprite_noop_return_slot(slot, &x, &y): stub
constexpr uint32_t kFreeRectLayer = 0x0C08C554;       // hud_sprite_layer_free_rect(slot), below
constexpr uint32_t kFreeRectSlot = 0x0C08C58A;        // hud_sprite_layer_free_rect_slot(slot), below
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;    // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kSpriteLayerFreeInRect = 0x0C122D4E;   // (layer, x0, y0, x1, [stack] y1)
constexpr uint32_t kCellFrame = 1;                    // the sprite frame placed and cleared
constexpr uint32_t kLayerFrame = 16385, kSlotFrame = 16387;   // sprite_layer_alloc frame words

// Clears layer 0's sprites in the rectangle sprite frame 1 covers at the position the stub `lookup` "returned".
void free_cell_rect(uint32_t lookup, uint32_t slot) {
    GuestFrame frame(16);   // saved pr and 12 bytes of locals: x at +0, y at +4, the layout entry at +8
    call_game(lookup, slot, frame[0], frame[4]);
    const uint32_t layout = sprite_layout(kCellFrame);
    store<uint32_t>(frame[8], layout);
    const uint32_t x = load<uint32_t>(frame[0]), y = load<uint32_t>(frame[4]);
    PushedWords pushed{load<uint8_t>(layout + 5) + y};
    call_game(kSpriteLayerFreeInRect, 0u, x, y, x + load<uint8_t>(load<uint32_t>(frame[8]) + 4));
}

}  // namespace

// hud_sprite_noop_return_layer / hud_sprite_noop_return_slot: the stubbed position lookups.
void cell_position_stub() {}

// hud_sprite_layer_free_rect.
void free_layer_cell(uint32_t slot) { free_cell_rect(kLayerCellPosition, slot); }

// hud_sprite_layer_free_rect_slot.
void free_slot_cell(uint32_t slot) { free_cell_rect(kSlotCellPosition, slot); }

// hud_sprite_layer_alloc_slot: clears the cell, then places the layer frame there when `show` is set.
void show_layer_cell(uint32_t slot, uint32_t show) {
    GuestFrame frame(20);   // saved pr and 16 bytes of locals: x, y, slot, show
    store<uint32_t>(frame[8], slot);
    store<uint32_t>(frame[12], show);
    call_game(kLayerCellPosition, slot, frame[0], frame[4]);
    call_game(kFreeRectLayer, load<uint32_t>(frame[8]));
    if (load<uint32_t>(frame[12]) != 0)
        call_game(kSpriteLayerAlloc, 0u, load<uint32_t>(frame[0]), load<uint32_t>(frame[4]), kLayerFrame);
}

// hud_sprite_layer_alloc_pair: places the slot frame one cell to the right of the position when `show` is set,
// else clears the cell.
void show_slot_cell(uint32_t slot, uint32_t show) {
    GuestFrame frame(20);   // saved pr and 16 bytes of locals: x, y, slot, show
    store<uint32_t>(frame[8], slot);
    store<uint32_t>(frame[12], show);
    call_game(kSlotCellPosition, slot, frame[0], frame[4]);
    if (load<uint32_t>(frame[12]) == 0) {
        call_game(kFreeRectSlot, load<uint32_t>(frame[8]));
    } else {
        call_game(kSpriteLayerAlloc, 0u, load<uint32_t>(frame[0]) + 1, load<uint32_t>(frame[4]), kSlotFrame);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C54C, hud_sprite_noop_return_layer, game::hud::cell_position_stub)
VS2_GAME_FUNCTION(0x0C08C550, hud_sprite_noop_return_slot, game::hud::cell_position_stub)
VS2_GAME_FUNCTION(0x0C08C554, hud_sprite_layer_free_rect, game::hud::free_layer_cell)
VS2_GAME_FUNCTION(0x0C08C58A, hud_sprite_layer_free_rect_slot, game::hud::free_slot_cell)
VS2_GAME_FUNCTION(0x0C08C646, hud_sprite_layer_alloc_slot, game::hud::show_layer_cell)
VS2_GAME_FUNCTION(0x0C08C6EA, hud_sprite_layer_alloc_pair, game::hud::show_slot_cell)
