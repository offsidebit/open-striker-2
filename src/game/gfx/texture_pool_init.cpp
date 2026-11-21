// Setting up the texture slot pool (see texture_pool.cpp for its reset and flush).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Lays the pool out from `base`: `slots` + 1 slot records of 60 bytes (tex_slots_setup), then, 8 bytes on, the
// table of `entries` + 1 reference entries {0, -1} (0C1ABFDC; the one before the first entry, index -1, included as
// tex_pool_reset does) and the free bitmap of ceil((entries + 1) / 32) words (0C1ABFE0, cleared); resets the
// reference base 0C1BED3C. MACL is saved and restored, as in the original.
void tex_pool_init(uint32_t base, int32_t slots, int32_t entries) {
    constexpr uint32_t kSlotsSetup = 0x0C025440;   // tex_slots_setup(base, count)
    constexpr uint32_t kSlotBytes = 60, kTableGap = 8, kReferenceBytes = 8;
    constexpr uint32_t kReferences = 0x0C1ABFDC, kBitmap = 0x0C1ABFE0;
    constexpr uint32_t kEntryCount = 0x0C18A600, kBitmapWords = 0x0C18A604, kReferenceBase = 0x0C1BED3C;
    constexpr int32_t kBitsPerWord = 32;
    constexpr uint32_t kFrameBytes = 20;           // two saved registers, pr, MACL and the base
    const SavedMacl saved_macl;
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], base);
    const int32_t slot_records = slots + 1, reference_entries = entries + 1;
    call_game(kSlotsSetup, base, slot_records);

    const uint32_t references =
        multiply_32(static_cast<uint32_t>(slot_records), kSlotBytes) + load<uint32_t>(frame[0]) + kTableGap;
    store<uint32_t>(kReferences, references);
    store<uint32_t>(kBitmap, static_cast<uint32_t>(reference_entries) * kReferenceBytes + references);
    store<int32_t>(kBitmapWords, (reference_entries + kBitsPerWord - 1) / kBitsPerWord);
    store<int32_t>(kEntryCount, entries);
    for (int32_t i = -1; i < load<int32_t>(kEntryCount); ++i) {
        const uint32_t offset = static_cast<uint32_t>(i) * kReferenceBytes;
        store<uint32_t>(load<uint32_t>(kReferences) + offset, 0);
        store<int32_t>(load<uint32_t>(kReferences) + offset + 4, -1);
    }
    for (int32_t i = 0; i < load<int32_t>(kBitmapWords); ++i) {
        store<uint32_t>(load<uint32_t>(kBitmap) + 4 * static_cast<uint32_t>(i), 0);
    }
    store<uint32_t>(kReferenceBase, 0);
}

// Loads the built-in texture described at 0C129CC8 (width and height as s16, format word, data pointer) into the
// fixed template slot 0C1ABFE4, then computes that slot's texture registers (tex_slot_compute_regs).
void tex_load_builtin() {
    constexpr uint32_t kBuiltin = 0x0C129CC8, kTemplateSlot = 0x0C1ABFE4;
    constexpr uint32_t kAllocByFormat = 0x0C04D28C;     // tex_alloc_by_format(slot, width, height, format)
    constexpr uint32_t kLoadTexture = 0x0C04D4DA;       // kmLoadTexture(slot, data, 0, 0)
    constexpr uint32_t kComputeRegisters = 0x0C025470;  // tex_slot_compute_regs(slot)
    {
        GuestFrame frame(8);   // saved register and pr
        call_game(kAllocByFormat, kTemplateSlot, static_cast<int32_t>(load<int16_t>(kBuiltin)),
                  static_cast<int32_t>(load<int16_t>(kBuiltin + 2)), load<uint32_t>(kBuiltin + 4));
        call_game(kLoadTexture, kTemplateSlot, load<uint32_t>(kBuiltin + 8), 0u, 0u);
    }
    tail_call_game(kComputeRegisters, kTemplateSlot);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C024FD0, tex_pool_init, game::gfx::tex_pool_init)
VS2_GAME_FUNCTION(0x0C0255B0, tex_load_builtin, game::gfx::tex_load_builtin)
