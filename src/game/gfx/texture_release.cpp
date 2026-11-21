// Releasing a texture reference.
//
// Texture references are 8-byte entries {use count, slot} at *0C1ABFDC; slots are the 60-byte records at
// *0C1BE578 (handle at +40, loaded at +44, owner at +56); *0C1B16DC maps a reference to its 16-bit texture index,
// whose 32-byte descriptor is at *0C1B16EC.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Drops one use of the texture reference of entry `index` of the 16-byte table `table` (or, in mode 1, of the
// reference stored at +12 of that entry), offset by the current reference base 0C1BED3C. When the last use goes:
// frees the slot's memory if it has no handle (a failure marks 0C1B16D8 = 2 and returns tex_free_slot's
// result), empties the slot, frees its bitmap bits, unlinks the reference, and - when 0C18A60C is clear and
// 0C1BEFC0 set - calls 0C025680 for a palettized texture (formats 5 and 6) whose palette index is below
// *0C20E184. Returns 0 otherwise. MACL is saved and restored, as in the original.
int32_t gfx_tex_release_slot(uint32_t table, uint32_t /*unused*/, uint32_t index, int32_t mode) {
    constexpr uint32_t kTableEntryBytes = 16, kEntryReference = 12;
    constexpr uint32_t kReferenceBase = 0x0C1BED3C, kReferences = 0x0C1ABFDC, kReferenceBytes = 8;
    constexpr uint32_t kSlots = 0x0C1BE578, kSlotBytes = 60, kSlotHandle = 40, kSlotLoaded = 44, kSlotOwner = 56;
    constexpr uint32_t kTextureIndices = 0x0C1B16DC, kDescriptors = 0x0C1B16EC, kDescriptorBytes = 32;
    constexpr uint32_t kDescriptorFormat = 12, kDescriptorPalette = 22;
    constexpr uint32_t kFreeSlot = 0x0C04D908;        // tex_free_slot(slot) -> 0 on success
    constexpr uint32_t kFreeSlotBit = 0x0C0252B0;     // tex_free_index(slot)
    constexpr uint32_t kFreeIndexBit = 0x0C02D32C;    // gfx_tex_free_index(index)
    constexpr uint32_t kPaletteRelease = 0x0C025680;  // (palette index)
    constexpr uint32_t kLastError = 0x0C1B16D8, kFreeFailed = 2;
    constexpr uint32_t kKeepPalettes = 0x0C18A60C, kPalettesEnabled = 0x0C1BEFC0, kPaletteLimit = 0x0C20E184;
    constexpr uint32_t kPalette4 = 5, kPalette8 = 6;
    constexpr uint32_t kFrameBytes = 68;              // pr, MACL and the locals
    const SavedMacl saved_macl;
    GuestFrame frame(kFrameBytes);

    uint32_t reference = index;
    if (mode == 1) reference = load<uint32_t>(table + index * kTableEntryBytes + kEntryReference);
    reference += load<uint32_t>(kReferenceBase);
    const auto entry = [reference] { return load<uint32_t>(kReferences) + reference * kReferenceBytes; };
    if (load<uint32_t>(entry()) == 0) return 0;
    store<uint32_t>(entry(), load<uint32_t>(entry()) - 1);
    if (load<uint32_t>(entry()) != 0) return 0;

    const uint32_t slot_index = load<uint32_t>(entry() + 4);
    const auto slot = [slot_index] { return multiply_32(kSlotBytes, slot_index) + load<uint32_t>(kSlots); };
    if (load<uint32_t>(slot() + kSlotHandle) == 0) {
        const int32_t result = call_game<int32_t>(kFreeSlot, slot());
        if (result != 0) {
            store<uint32_t>(kLastError, kFreeFailed);
            return result;
        }
    }
    store<uint32_t>(slot() + kSlotLoaded, 0);
    store<int32_t>(slot() + kSlotOwner, -1);
    const int32_t texture = load<int16_t>(load<uint32_t>(kTextureIndices) + 2 * reference);
    call_game(kFreeSlotBit, slot_index);
    call_game(kFreeIndexBit, texture);
    store<int32_t>(load<uint32_t>(kReferences) + reference * kReferenceBytes + 4, -1);
    store<int16_t>(load<uint32_t>(kTextureIndices) + 2 * reference, -1);
    if (load<uint32_t>(kKeepPalettes) != 0) return 0;

    const uint32_t descriptor = load<uint32_t>(kDescriptors) + static_cast<uint32_t>(texture) * kDescriptorBytes;
    const uint32_t format = (load<uint32_t>(descriptor + kDescriptorFormat) >> 27) & 7;
    const int32_t palette = load<uint16_t>(descriptor + kDescriptorPalette);
    if (load<uint32_t>(kPalettesEnabled) == 0) return 0;
    if (format != kPalette4 && format != kPalette8) return 0;
    if (palette >= load<int16_t>(kPaletteLimit)) return 0;
    call_game(kPaletteRelease, palette);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02C550, gfx_tex_release_slot, game::gfx::gfx_tex_release_slot)
