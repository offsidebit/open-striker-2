// One-store setters of graphics globals: the tile accelerator's state word, the vertex buffer pair, the register
// block's head word, and two record fields.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kTaInitState = 0x0C18AD44;      // flags of the tile accelerator set-up
constexpr uint32_t kVertexBufferBase = 0x0C23AA9C, kVertexBufferBytes = 0x0C23AAA0;
constexpr uint32_t kRegisterBlock = 0x0C1AC480;     // first word: the block's head
constexpr uint32_t kStretchLevel = 0x0C18A614;      // word copied into +4 of a caller's record

}  // namespace

// gfx_or_global_flags: ORs `bits` into the tile accelerator's state word and returns the new value.
uint32_t gfx_or_global_flags(uint32_t bits) {
    const uint32_t flags = load<uint32_t>(kTaInitState) | bits;
    store<uint32_t>(kTaInitState, flags);
    return flags;
}

// gfx_store_global_pointer: replaces the tile accelerator's state word with `value` and returns it.
uint32_t gfx_store_global_pointer(uint32_t value) {
    store<uint32_t>(kTaInitState, value);
    return value;
}

// gfx_store_two_pointers: sets the vertex buffer's base and size. Returns 0.
uint32_t gfx_store_two_pointers(uint32_t base, uint32_t bytes) {
    store<uint32_t>(kVertexBufferBase, base);
    store<uint32_t>(kVertexBufferBytes, bytes);
    return 0;
}

// gfx_set_register_block_head_word: the first word of the register block = `value`.
void gfx_set_register_block_head_word(uint32_t value) { store<uint32_t>(kRegisterBlock, value); }

// gfx_store_global_word_in_field_4: record +4 = the word at 0C18A614.
void gfx_store_global_word_in_field_4(uint32_t record) {
    store<uint32_t>(record + 4, load<uint32_t>(kStretchLevel));
}

// gfx_store_one_at_offset4: record +4 = 1.
void gfx_store_one_at_offset4(uint32_t record) { store<uint32_t>(record + 4, 1u); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C051480, gfx_or_global_flags, game::gfx::gfx_or_global_flags)
VS2_GAME_FUNCTION(0x0C051500, gfx_store_global_pointer, game::gfx::gfx_store_global_pointer)
VS2_GAME_FUNCTION(0x0C04B440, gfx_store_two_pointers, game::gfx::gfx_store_two_pointers)
VS2_GAME_FUNCTION(0x0C028040, gfx_set_register_block_head_word, game::gfx::gfx_set_register_block_head_word)
VS2_GAME_FUNCTION(0x0C025920, gfx_store_global_word_in_field_4, game::gfx::gfx_store_global_word_in_field_4)
VS2_GAME_FUNCTION(0x0C04A0F2, gfx_store_one_at_offset4, game::gfx::gfx_store_one_at_offset4)
