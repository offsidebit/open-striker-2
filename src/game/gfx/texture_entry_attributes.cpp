// Merging a texture slot's attribute words into a polygon descriptor, and the call of one of the graphics event
// callbacks (the {function, argument} table of gfx/vblank_handler.cpp; the texture allocator calls it too).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kTextureEntries = 0x0C1ABFDC;   // word: 8-byte entries (+0 use count, +4 slot number)
constexpr uint32_t kTextureSlots = 0x0C1BE578;     // word: 60-byte slot records
constexpr uint32_t kSlotBytes = 60;
constexpr uint32_t kSlotAttributeA = 48, kSlotAttributeB = 52;
constexpr uint32_t kDescriptorWordA = 8, kDescriptorWordB = 12;
constexpr uint32_t kKeptBitsA = 0xFFFFFFC0;        // the descriptor's +8 keeps all but its low 6 bits

constexpr uint32_t kEventCallbacks = 0x0C23A88C;   // {function, argument} per event

}  // namespace

// tex_merge_slot_attr_into_descriptor: the slot of texture entry `entry` gives the descriptor its attribute words:
// +8 = (+8 without its low 6 bits) | slot +48, +12 = slot +52. MACL is saved and restored around the slot address
// multiplication; T keeps bit 29 of `entry` (the original's shll).
void merge_slot_attributes(uint32_t descriptor, uint32_t entry) {
    const SavedMacl savedMacl;
    g_cpu.t = (entry << 2) >> 31;
    const uint32_t slot = load<uint32_t>(load<uint32_t>(kTextureEntries) + 8 * entry + 4);
    const uint32_t wordA = load<uint32_t>(descriptor + kDescriptorWordA) & kKeptBitsA;
    const uint32_t record = multiply_32(slot, kSlotBytes) + load<uint32_t>(kTextureSlots);
    const uint32_t attributeA = load<uint32_t>(record + kSlotAttributeA);
    const uint32_t attributeB = load<uint32_t>(record + kSlotAttributeB);
    store<uint32_t>(descriptor + kDescriptorWordA, wordA | attributeA);
    store<uint32_t>(descriptor + kDescriptorWordB, attributeB);
}

// tex_index_table_lookup (gfx_call_event_callback): jumps to the callback of event `index` with its argument word
// (a tail jump: the callee returns to this function's caller). The original leaves the index and its offset in the
// two words below the stack pointer, and bit 29 of the index in T.
uint32_t call_event_callback(uint32_t index) {
    const uint32_t offset = index << 3;
    store<uint32_t>(g_cpu.r[15] - 8, index);
    store<uint32_t>(g_cpu.r[15] - 4, offset);
    g_cpu.t = (index << 2) >> 31;
    const uint32_t function = load<uint32_t>(kEventCallbacks + offset);
    return tail_call_game<uint32_t>(function, load<uint32_t>(kEventCallbacks + offset + 4));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0252E0, tex_merge_slot_attr_into_descriptor, game::gfx::merge_slot_attributes)
VS2_GAME_FUNCTION(0x0C0589D2, tex_index_table_lookup, game::gfx::call_event_callback)
