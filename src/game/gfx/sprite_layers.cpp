// The sprite layer table: 12-byte layer entries (sprite records at +0, item records at +4, item count at +8).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // number of sprite layers
constexpr uint32_t kSpriteLayerTable = 0x0C362324;   // pointer to the 12-byte layer entries

constexpr uint16_t kSpriteInUse = 0x0001;            // bit 0 of a sprite's flag halfword
constexpr uint16_t kClearInUse = 0xFFFE;

SpriteLayerEntry sprite_entry(int32_t layer) {
    return SpriteLayerEntry(load<uint32_t>(kSpriteLayerTable) + static_cast<uint32_t>(layer) * SpriteLayerEntry::kBytes);
}

// The layer's sprite records, or 0 when `layer` is not below the layer count (sprite_layer_get_checked).
uint32_t layer_sprites(int32_t layer) {
    if (layer >= load<int32_t>(kSpriteLayerCount)) return 0;
    return sprite_entry(layer).sprites();
}

// A sprite's position and frame, as the free/find routines compare them.
class SpriteSlot : public SpriteRecord92 {
public:
    using SpriteRecord92::SpriteRecord92;
    uint16_t frame() const { return load<uint16_t>(at(2)); }   // frame number, without the 0x8000 variant bit
    uint16_t x() const { return load<uint16_t>(at(4)); }
    uint16_t y() const { return load<uint16_t>(at(6)); }
};

}  // namespace

// Sets the sprite layer table (`table` at 0C362324, `count` layers at 0C362310), then continues into the layer
// reset at 0C122574, which clears every layer's records.
void sprite_layer_init(uint32_t table, uint32_t count) {
    constexpr uint32_t kResetLayers = 0x0C122574;
    store<uint32_t>(kSpriteLayerTable, table);
    store<uint32_t>(kSpriteLayerCount, count);
    tail_call_game(kResetLayers);   // the original branches there with its arguments still in place
}

// Frees (clears the in-use bit of) every in-use sprite of `layer` shown at (x, y) with `frame` (the 0x8000 variant
// bit of the frame is ignored). The sprite count is re-read on every step, as the original does. Returns 0.
int32_t sprite_layer_free_at_position(int32_t layer, uint32_t x, uint32_t y, uint32_t frame) {
    constexpr uint32_t kFrameMask = 0x7FFF;
    if (layer >= load<int32_t>(kSpriteLayerCount)) return 0;
    uint32_t record = layer_sprites(layer);
    if (record == 0) return 0;
    mem_pref(record);   // cache prefetch of the first record (no effect on the emulated state)
    const uint32_t wantedFrame = frame & kFrameMask;
    for (int32_t index = 0; index < sprite_entry(layer).signed_count(); ++index, record += SpriteRecord92::kBytes) {
        const SpriteSlot sprite(record);
        if ((sprite.flags() & kSpriteInUse) == 0) continue;
        if (sprite.x() != x || sprite.y() != y || sprite.frame() != wantedFrame) continue;
        sprite.set_flags(sprite.flags() & kClearInUse);
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C122530, sprite_layer_init, game::gfx::sprite_layer_init)
VS2_GAME_FUNCTION(0x0C12287C, sprite_layer_free_at_position, game::gfx::sprite_layer_free_at_position)
