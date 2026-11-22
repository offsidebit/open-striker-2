// Re-reading a texture slot's attributes into its descriptor (the per-slot step of gfx_tex_query_all).
//
// Texture references are 8-byte entries {use count, slot} at *0C1ABFDC, offset by the current reference base
// 0C1BED3C; *0C1B16DC maps a reference to its 16-bit texture index, whose 32-byte descriptor is at *0C1B16EC
// (see texture_acquire.cpp).
#include <cstdint>

#include "abi.h"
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
constexpr uint32_t kEntryReference = 12;          // mode 1: the reference is read from +12 of an entry

constexpr uint32_t kGetSlotAttributes = 0x0C025410;  // tex_get_slot_attr(descriptor, slot)

// The original (compiled without optimisation) keeps its arguments and locals in its stack frame; later code
// reads stale words at this depth, so the rewrite stores its locals there too.
constexpr uint32_t kFrameBytes = 36;  // pr and eight local words
constexpr uint32_t kLocalTexture = 0, kLocalReference = 4, kLocalResult = 8, kLocalPaletteBank = 12;
constexpr uint32_t kLocalEntry = 16, kLocalMode = 20, kLocalIndex = 24, kLocalTable = 28;

constexpr int32_t kModeEntryReference = 1;
constexpr int32_t kResultOk = 0, kResultUnused = -1;

uint32_t reference_entry(uint32_t reference) { return load<uint32_t>(kReferences) + reference * kReferenceBytes; }

uint32_t descriptor_of(int32_t texture) {
    return static_cast<uint32_t>(texture) * kDescriptorBytes + load<uint32_t>(kDescriptors);
}

}  // namespace

// Refreshes the descriptor of texture reference `index` (offset by the active bank's base) from its slot with
// tex_get_slot_attr, keeping the descriptor's palette bank. Returns -1 when the reference has no uses (nothing is
// touched), else 0. `table` is stored but never used.
//
// In mode 1 the reference is meant to come from +12 of the caller's table entry, but the entry pointer the original
// reads (frame word +16) is never set: it uses whatever an earlier call left in that stack slot. The rewrite reads
// the same slot at the same depth.
int32_t tex_reload_slot_attributes(uint32_t table, uint32_t index, int32_t mode) {
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kLocalTable], table);
    store<uint32_t>(frame[kLocalIndex], index);
    store<int32_t>(frame[kLocalMode], mode);
    store<int32_t>(frame[kLocalResult], kResultOk);

    uint32_t reference = index;
    if (mode == kModeEntryReference) {
        reference = load<uint32_t>(load<uint32_t>(frame[kLocalEntry]) + kEntryReference);
        store<uint32_t>(frame[kLocalIndex], reference);
    }
    reference += load<uint32_t>(kReferenceBase);
    store<uint32_t>(frame[kLocalIndex], reference);
    store<uint32_t>(frame[kLocalReference], reference);

    if (load<uint32_t>(reference_entry(reference)) == 0) {
        store<int32_t>(frame[kLocalResult], kResultUnused);
        return kResultUnused;
    }

    const uint32_t slot = load<uint32_t>(reference_entry(reference) + kReferenceSlot);
    store<uint32_t>(frame[kLocalIndex], slot);
    const int32_t texture = load<int16_t>(reference * 2 + load<uint32_t>(kTextureIndices));
    store<int32_t>(frame[kLocalTexture], texture);
    const uint32_t paletteBank = load<uint32_t>(descriptor_of(texture) + kDescriptorFormat) & kPaletteBankBits;
    store<uint32_t>(frame[kLocalPaletteBank], paletteBank);

    call_game(kGetSlotAttributes, descriptor_of(texture), slot);

    const uint32_t format = descriptor_of(texture) + kDescriptorFormat;
    store<uint32_t>(format, load<uint32_t>(format) | paletteBank);
    return kResultOk;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02C3A8, tex_reload_slot_attributes, game::gfx::tex_reload_slot_attributes)
