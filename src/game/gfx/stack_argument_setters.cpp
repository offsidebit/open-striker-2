// Small setters that take their last argument on the stack (the word at the caller's stack pointer): two PVR
// register writers whose only argument is the stacked value, and two sprite-layer helpers with a fifth argument.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;   // pvr_write_reg(offset, value)
constexpr uint32_t kSpriteAlloc = 0x0C122798;        // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kLayerChecked = 0x0C1225DC;       // sprite_layer_get_checked(layer): the layer's sprites or 0
constexpr uint32_t kLayerRecord = 0x0C12253A;        // sprite_layer_get_field0(layer): the layer's record
constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // word: number of sprite layers

// Writes the stacked value to PVR register `offset`. The frame is the saved pr.
int32_t write_stacked_register(uint32_t offset, uint32_t value) {
    GuestFrame frame(4);
    call_game(kPvrWriteRegister, offset, value);
    return 0;
}

}  // namespace

// pvr_set_reg_0xb0: writes PVR register 0xB0 with the stack argument. Returns 0.
int32_t pvr_set_reg_0xb0() { return write_stacked_register(0xB0, stack_argument(0)); }

// pvr_set_reg_0x40: writes PVR register 0x40 with the stack argument. Returns 0.
int32_t pvr_set_reg_0x40() { return write_stacked_register(0x40, stack_argument(0)); }

// sprite_layer_alloc_flags: allocates a sprite as sprite_layer_alloc does and ORs the stack argument into its
// flags word (+52). Returns the sprite, or 0 when none was allocated.
uint32_t sprite_layer_alloc_flags(uint32_t layer, uint32_t x, uint32_t y, uint32_t frame) {
    constexpr uint32_t kSpriteFlags = 52;
    const uint32_t flags = stack_argument(0);
    GuestFrame saved(4);
    const uint32_t sprite = call_game<uint32_t>(kSpriteAlloc, layer, x, y, frame);
    if (sprite == 0) return 0;
    store<uint32_t>(sprite + kSpriteFlags, load<uint32_t>(sprite + kSpriteFlags) | flags);
    return sprite;
}

// sprite_layer_set_words: for an existing layer that has sprites, sets bit 2 of its record's flags and stores the four
// words `first`, `second`, `third` and the stack argument at +4 .. +16 of the record (looked up again for each
// store, as the original does).
void sprite_layer_set_words(int32_t layer, uint32_t first, uint32_t second, uint32_t third) {
    constexpr uint16_t kWordsSet = 0x4;
    const uint32_t fourth = stack_argument(0);
    GuestFrame frame(20);   // saved register, pr and the three register arguments
    if (layer >= load<int32_t>(kSpriteLayerCount)) return;
    if (call_game<uint32_t>(kLayerChecked, layer) == 0) return;
    const auto record = [layer] { return call_game<uint32_t>(kLayerRecord, layer); };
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
