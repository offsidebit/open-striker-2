// Small setters: two PVR register writers whose only argument is a word passed by value on the stack, and two
// sprite-layer helpers.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // word: number of sprite layers

// Writes `value` to PVR register `offset`.
int32_t write_register(uint32_t offset, uint32_t value) {
    call::pvr_write_reg(offset, value);
    return 0;
}

}  // namespace

// pvr_set_reg_0xb0: writes PVR register 0xB0 with a packed word passed by value. Returns 0.
int32_t pvr_set_reg_0xb0(StackWord value) { return write_register(0xB0, value.value); }

// pvr_set_reg_0x40: writes PVR register 0x40 with a packed word passed by value. Returns 0.
int32_t pvr_set_reg_0x40(StackWord value) { return write_register(0x40, value.value); }

// sprite_layer_alloc_flags: allocates a sprite as sprite_layer_alloc does and ORs `flags` into its
// flags word (+52). Returns the sprite, or 0 when none was allocated.
uint32_t sprite_layer_alloc_flags(uint32_t layer, uint32_t x, uint32_t y, uint32_t frame, uint32_t flags) {
    constexpr uint32_t kSpriteFlags = 52;
    const uint32_t sprite = call::sprite_layer_alloc(layer, x, y, frame);
    if (sprite == 0) return 0;
    store<uint32_t>(sprite + kSpriteFlags, load<uint32_t>(sprite + kSpriteFlags) | flags);
    return sprite;
}

// sprite_layer_set_words: for an existing layer that has sprites, sets bit 2 of its record's flags and stores the four
// words `first`, `second`, `third` and `fourth` at +4 .. +16 of the record (looked up again for each
// store, as the original does).
void sprite_layer_set_words(int32_t layer, uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint16_t kWordsSet = 0x4;
    if (layer >= load<int32_t>(kSpriteLayerCount)) return;
    if (call::sprite_layer_get_checked(layer) == 0) return;
    const auto record = [layer] { return call::sprite_layer_get_field0(layer); };
    const SpriteLayerRecord flagged(record());
    flagged.set_flags(static_cast<uint16_t>(flagged.flags() | kWordsSet));
    const uint32_t words[4] = {first, second, third, fourth};
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(record() + 4 + 4 * i, words[i]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04AD6E, pvr_set_reg_0xb0, game::gfx::pvr_set_reg_0xb0)
VS2_GAME_FUNCTION(0x0C04AF56, pvr_set_reg_0x40, game::gfx::pvr_set_reg_0x40)
VS2_GAME_FUNCTION(0x0C122756, sprite_layer_alloc_flags, game::gfx::sprite_layer_alloc_flags)
VS2_GAME_FUNCTION(0x0C122E6A, sprite_layer_set_words, game::gfx::sprite_layer_set_words)
