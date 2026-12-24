// Re-reading a texture slot's attributes into its descriptor (the per-slot step of gfx_tex_query_all).
//
// Texture references are 8-byte entries {use count, slot} at *0C1ABFDC, offset by the current reference base
// 0C1BED3C; *0C1B16DC maps a reference to its 16-bit texture index, whose 32-byte descriptor is at *0C1B16EC
// (see texture_acquire.cpp).
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kReferenceBase = 0x0C1BED3C;   // word: first reference of the active texture bank
constexpr uint32_t kReferences = 0x0C1ABFDC;      // word: address of the reference entries
constexpr uint32_t kReferenceBytes = 8, kReferenceSlot = 4;
constexpr uint32_t kTextureIndices = 0x0C1B16DC;  // word: address of the s16 texture index per reference
constexpr uint32_t kDescriptors = 0x0C1B16EC;     // word: address of the 32-byte texture descriptors
constexpr uint32_t kDescriptorBytes = 32;
constexpr uint32_t kDescriptorFormat = 12;        // u32: format in bits 27..29, palette bank in bits 21..26
constexpr uint32_t kPaletteBankBits = 0x07E00000;

constexpr int32_t kResultOk = 0, kResultUnused = -1;

uint32_t reference_entry(uint32_t reference) { return load<uint32_t>(kReferences) + reference * kReferenceBytes; }

uint32_t descriptor_of(int32_t texture) {
    return static_cast<uint32_t>(texture) * kDescriptorBytes + load<uint32_t>(kDescriptors);
}

}  // namespace

// Refreshes the descriptor of texture reference `index` (offset by the active bank's base) from its slot with
// tex_get_slot_attr, keeping the descriptor's palette bank. Returns -1 when the reference has no uses (nothing is
// touched), else 0. The game only calls it with mode 0 (the original's mode 1 took the reference through a pointer
// it never set).
int32_t tex_reload_slot_attributes(uint32_t /*table*/, uint32_t index, int32_t /*mode*/) {
    const uint32_t reference = index + load<uint32_t>(kReferenceBase);
    if (load<uint32_t>(reference_entry(reference)) == 0) return kResultUnused;

    const uint32_t slot = load<uint32_t>(reference_entry(reference) + kReferenceSlot);
    const int32_t texture = load<int16_t>(reference * 2 + load<uint32_t>(kTextureIndices));
    const uint32_t paletteBank = load<uint32_t>(descriptor_of(texture) + kDescriptorFormat) & kPaletteBankBits;

    call::tex_get_slot_attr(descriptor_of(texture), slot);

    const uint32_t format = descriptor_of(texture) + kDescriptorFormat;
    store<uint32_t>(format, load<uint32_t>(format) | paletteBank);
    return kResultOk;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02C3A8, tex_reload_slot_attributes, game::gfx::tex_reload_slot_attributes)
