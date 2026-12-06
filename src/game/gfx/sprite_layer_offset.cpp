// Clearing a sprite layer's offset.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // word: number of sprite layers
constexpr uint32_t kLayerChecked = 0x0C1225DC;       // sprite_layer_get_checked(layer): the layer's sprites or 0
constexpr uint32_t kLayerRecord = 0x0C12253A;        // sprite_layer_get_field0(layer): the layer's record
constexpr uint16_t kOffsetSet = 0x2;                 // record flags bit 1
constexpr uint32_t kOffsetX = 24, kOffsetY = 28;     // floats

}  // namespace

// gfx_find_sprite_layer_record: for an existing layer that has sprites, clears bit 1 of its record's flags and sets
// its offset (+24, +28) to 0 - looking the record up again for each store, as the original does. The original
// keeps r14, fr15 and pr on the stack.
void sprite_layer_clear_offset(int32_t layer) {
    GuestFrame frame(12);
    if (layer >= load<int32_t>(kSpriteLayerCount)) return;
    if (call_game<uint32_t>(kLayerChecked, layer) == 0) return;
    const uint32_t flags = call_game<uint32_t>(kLayerRecord, layer);
    store<uint16_t>(flags, static_cast<uint16_t>(load<uint16_t>(flags) & ~kOffsetSet));
    store<float>(call_game<uint32_t>(kLayerRecord, layer) + kOffsetX, 0.0f);
    store<float>(call_game<uint32_t>(kLayerRecord, layer) + kOffsetY, 0.0f);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C122E2A, gfx_find_sprite_layer_record, game::gfx::sprite_layer_clear_offset)
