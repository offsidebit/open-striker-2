// Clearing every sprite layer's records (the reset sprite_layer_init continues into).
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "libc/functions.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;
constexpr uint32_t kLayerRecordBytes = 56, kSpriteRecordBytes = 92;
constexpr uint32_t kLayerState = 2;                    // int16 in the layer record
constexpr uint16_t kLayerStateCleared = 3;

}  // namespace

// For each layer: clears its sprite records - the original clears the first one once per sprite, never advancing
// (kept) - then its layer record, and sets the record's state halfword to 3. Counts are re-read every time round.
void gfx_clear_sprite_layer_slot() {
    for (int32_t layer = 0;;) {
        if (layer >= load<int32_t>(kSpriteLayerCount)) break;
        loop_back_edge(0x0C122590);
        const uint32_t sprites = call::sprite_layer_get_field4(layer);
        for (int32_t sprite = 0;;) {
            if (sprite >= static_cast<int32_t>(call::sprite_layer_get_count(layer))) break;
            loop_back_edge(0x0C12259A);
            call::mem_set_bytes(sprites, 0u, kSpriteRecordBytes);
            ++sprite;
        }
        call::mem_set_bytes(call::sprite_layer_get_field0(layer), 0u, kLayerRecordBytes);
        store<uint16_t>(call::sprite_layer_get_field0(layer) + kLayerState, kLayerStateCleared);
        ++layer;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C122574, gfx_clear_sprite_layer_slot, game::gfx::gfx_clear_sprite_layer_slot)
