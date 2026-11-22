// Taking a texture reference (the counterpart of gfx_tex_release_slot in texture_release.cpp).
//
// Texture references are 8-byte entries {use count, slot} at *0C1ABFDC; slots are the 60-byte records at
// *0C1BE578 (use count at +44, owner at +56); *0C1B16DC maps a reference to its 16-bit texture index, whose
// 32-byte descriptor is at *0C1B16EC. Palettised textures (formats 5 and 6) get a palette bank through the
// 8-byte palette cache entries at *0C20E198, filled from the 12-byte palette records at *0C1BEFC0.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDescriptorFormat = 12;   // u32: format in bits 27..29, palette bank in bits 21..26
constexpr uint32_t kDescriptorPalette = 22;  // s16: palette number, -1 for none
constexpr uint32_t kFormatShift = 27, kFormatMask = 7;

// Puts `bank` into the palette-bank bits of the descriptor's format word.
void set_palette_bank(uint32_t descriptor, uint32_t bank) {
    constexpr uint32_t kKeepBits = 0xF81FFFFF, kBankShift = 21;
    const uint32_t format = load<uint32_t>(descriptor + kDescriptorFormat);
    store<uint32_t>(descriptor + kDescriptorFormat, (format & kKeepBits) | (bank << kBankShift));
}

}  // namespace

// Takes one use of the texture reference of entry `index` of the 16-byte table `table` (or, in mode 1, of the
// reference stored at +12 of that entry), offset by the current reference base 0C1BED3C. A reference without uses
// first gets a slot (tex_alloc_index), and one without a texture index gets one (tex_alloc_bitmap_bit; when none is
// left, 0C1B16D8 = 3 and the result is 2). A slot nobody uses yet is loaded from the entry (tex_load_slot with the
// entry's +8) and claimed; then its use count goes up and the texture's descriptor is set up for it.
//
// With a palette table (`palettes`, one word per table entry) the descriptor's palette is first cleared to -1.
// When 0C18A60C is set, a palettised texture just takes its palette number as its bank. Otherwise, with palettes
// enabled (*0C1BEFC0) and the number below *0C20E184, the descriptor records the palette and takes the cached
// bank - a palette not cached yet is copied into a newly allocated bank (bank 0 when that fails). Returns 0.
// MACL is saved and restored, as in the original.
int32_t tex_slot_acquire_ref(uint32_t table, uint32_t palettes, uint32_t index, int32_t mode) {
    constexpr uint32_t kTableEntryBytes = 16, kEntryReference = 12, kEntryLoadArgument = 8;
    constexpr uint32_t kReferenceBase = 0x0C1BED3C, kReferences = 0x0C1ABFDC, kReferenceBytes = 8;
    constexpr uint32_t kSlots = 0x0C1BE578, kSlotBytes = 60, kSlotUses = 44, kSlotOwner = 56;
    constexpr uint32_t kTextureIndices = 0x0C1B16DC, kDescriptors = 0x0C1B16EC, kDescriptorBytes = 32;
    constexpr int32_t kNoTexture = -1;
    constexpr uint32_t kLastError = 0x0C1B16D8, kOutOfTextures = 3;
    constexpr int32_t kResultOutOfTextures = 2;
    constexpr uint32_t kKeepPalettes = 0x0C18A60C, kPaletteRecords = 0x0C1BEFC0, kPaletteLimit = 0x0C20E184;
    constexpr uint32_t kPaletteCache = 0x0C20E198, kPaletteRecordBytes = 12, kPaletteCacheBytes = 8;
    constexpr uint32_t kPalette4 = 5, kPalette8 = 6;
    constexpr uint32_t kAllocSlot = 0x0C025230;         // tex_alloc_index() -> slot or -1
    constexpr uint32_t kAllocTexture = 0x0C02D28E;      // tex_alloc_bitmap_bit() -> texture index or -1
    constexpr uint32_t kLoadSlot = 0x0C024F50;          // tex_load_slot(entry, slot, argument)
    constexpr uint32_t kClearSlot = 0x0C025500;         // tex_slot_clear(slot)
    constexpr uint32_t kInitDescriptor = 0x0C02D1FA;    // gfx_tex_header_init(descriptor, slot)
    constexpr uint32_t kAllocBank = 0x0C025750;         // (size code, colours) -> palette bank, negative on failure
    constexpr uint32_t kReserveBank = 0x0C025810;       // (bank, colours)
    constexpr uint32_t kCopyPalette = 0x0C028670;       // pal_copy_entries(first entry, source, colours)
    constexpr uint32_t kBankEntriesShift = 4;           // 16 palette entries per bank
    constexpr uint32_t kBlockColours = 16, kBlockShift = 4;
    constexpr uint32_t kFrameBytes = 84;                // saved r8, pr and MACL, and the locals
    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);

    const uint32_t entry = table + index * kTableEntryBytes;
    uint32_t reference = index;
    if (mode == 1) reference = load<uint32_t>(entry + kEntryReference);
    reference += load<uint32_t>(kReferenceBase);
    const auto referenceEntry = [reference] { return load<uint32_t>(kReferences) + reference * kReferenceBytes; };
    if (load<uint32_t>(referenceEntry()) == 0) {
        const uint32_t slotField = referenceEntry() + 4;   // located before the allocation runs
        store<uint32_t>(slotField, call_game<uint32_t>(kAllocSlot));
    }
    store<uint32_t>(referenceEntry(), load<uint32_t>(referenceEntry()) + 1);
    const uint32_t slotIndex = load<uint32_t>(referenceEntry() + 4);
    const uint32_t slot = multiply_32(slotIndex, kSlotBytes) + load<uint32_t>(kSlots);

    int32_t texture = load<int16_t>(load<uint32_t>(kTextureIndices) + 2 * reference);
    if (texture == kNoTexture) {
        texture = call_game<int32_t>(kAllocTexture);
        if (texture == kNoTexture) {
            store<uint32_t>(kLastError, kOutOfTextures);
            return kResultOutOfTextures;
        }
        store<int16_t>(load<uint32_t>(kTextureIndices) + 2 * reference, static_cast<int16_t>(texture));
    }

    if (load<uint32_t>(slot + kSlotUses) == 0) {
        // The original also gathers the loader's result into a status word that it never returns.
        call_game(kLoadSlot, entry, slotIndex, load<uint32_t>(entry + kEntryLoadArgument));
        call_game(kClearSlot, slotIndex);
        store<uint32_t>(slot + kSlotOwner, slotIndex);
    }
    store<uint32_t>(slot + kSlotUses, load<uint32_t>(slot + kSlotUses) + 1);
    const uint32_t textureOffset = static_cast<uint32_t>(texture) * kDescriptorBytes;
    call_game(kInitDescriptor, load<uint32_t>(kDescriptors) + textureOffset, slotIndex);
    if (palettes == 0) return 0;

    const int32_t palette = load<int32_t>(palettes + 4 * index);
    const uint32_t descriptor = load<uint32_t>(kDescriptors) + textureOffset;
    const uint32_t format = (load<uint32_t>(descriptor + kDescriptorFormat) >> kFormatShift) & kFormatMask;
    const bool palettised = format == kPalette4 || format == kPalette8;
    store<uint16_t>(descriptor + kDescriptorPalette, 0xFFFF);
    if (load<uint32_t>(kKeepPalettes) != 0) {
        if (palettised) set_palette_bank(descriptor, static_cast<uint32_t>(palette));
        return 0;
    }
    if (load<uint32_t>(kPaletteRecords) == 0) return 0;
    if (!palettised) return 0;
    if (palette >= load<int16_t>(kPaletteLimit)) return 0;

    store<int16_t>(descriptor + kDescriptorPalette, static_cast<int16_t>(palette));
    const uint32_t paletteOffset = static_cast<uint32_t>(palette);
    const uint32_t record = load<uint32_t>(kPaletteRecords) + kPaletteRecordBytes * paletteOffset;
    const uint32_t cached = load<uint32_t>(kPaletteCache) + kPaletteCacheBytes * paletteOffset;
    // Palette record: size code (s8 +2, also read as s16), colour source (+4), colour count (+8).
    // Cache entry: bank (s16 +0), size code (+2), 16-colour blocks (+3), uses (s16 +4), palette number (s16 +6).
    int32_t bank;
    if (load<int16_t>(cached + 4) != 0) {
        store<int16_t>(cached + 4, static_cast<int16_t>(load<int16_t>(cached + 4) + 1));
        bank = load<int16_t>(cached);
    } else {
        store<int8_t>(cached + 2, load<int8_t>(record + 2));
        // The number of 16-colour blocks, rounded up (an arithmetic shift, as in the original).
        const int32_t blocks = static_cast<int32_t>(load<uint32_t>(record + 8) + (kBlockColours - 1)) >> kBlockShift;
        store<int8_t>(cached + 3, static_cast<int8_t>(blocks));
        store<int16_t>(cached + 4, 1);
        store<int16_t>(cached + 6, static_cast<int16_t>(palette));
        const uint32_t colours = load<uint32_t>(record + 8);
        bank = call_game<int32_t>(kAllocBank, static_cast<int32_t>(load<int16_t>(record + 2)), colours);
        if (bank >= 0) {
            store<int16_t>(cached, static_cast<int16_t>(bank));
            call_game(kReserveBank, bank, colours);
            const uint32_t firstEntry = static_cast<uint32_t>(bank) << kBankEntriesShift;
            call_game(kCopyPalette, firstEntry, load<uint32_t>(record + 4), colours);
        } else {
            bank = 0;
        }
    }
    set_palette_bank(descriptor, static_cast<uint32_t>(bank));
    return 0;
}

// Loads the textures of a chain of part records (80-byte polygon headers, each followed by +76 more bytes), one new
// texture per call. The chain starts at `first`, or - when that is 0 - at +24 of `model` (nothing to do, result 0,
// when the model's first word is negative or its +24 is 0). For each part with a texture (entry index +32 of the
// texture table `table`, 16-byte entries; in mode 1 the entry's +12 is the reference) the reference gets one more
// use and, through the reference's slot, the slot one more user; a slot nobody used yet is loaded from the entry
// (tex_load_slot, whose results are or-ed into the return value). A part without a texture gets flag bits 0 and
// 0x400000 instead. Every part's header word takes the clip mode (0C18A618, bits 16-17) and bits 0x8C0000, and its
// descriptor words come from the slot (or the defaults); palettised parts get their palette bank as in
// tex_slot_acquire_ref, from the palette number at +60. After a part that loaded a texture the walk stops and
// *`resume` receives the next part, to continue from there; at the end of the chain *`resume` is 0.
int32_t tex_load_part_textures(uint32_t model, uint32_t table, uint32_t first, uint32_t resume) {
    constexpr uint32_t kFrameBytes = 52;   // r8..r14, pr, MACL and four locals
    constexpr uint32_t kModelFlags = 0, kModelParts = 24;
    constexpr uint32_t kPartHeader = 0, kPartWord4 = 4, kPartTexture = 32, kPartPalette = 60, kPartExtraBytes = 76;
    constexpr uint32_t kPartBytes = 80;
    constexpr uint32_t kUntextured = 1, kUntexturedWord4 = 0x400000;
    constexpr uint32_t kClipModeMask = 0xFFFCFFFF, kClipMode = 0x0C18A618, kHeaderBits = 0x8C0000;
    constexpr uint32_t kTableEntryBytes = 16, kEntryReference = 12, kEntryLoadArgument = 8;
    constexpr uint32_t kReferenceBase = 0x0C1BED3C, kReferences = 0x0C1ABFDC, kReferenceBytes = 8;
    constexpr uint32_t kSlots = 0x0C1BE578, kSlotBytes = 60, kSlotUses = 44, kSlotOwner = 56;
    constexpr uint32_t kKeepPalettes = 0x0C18A60C, kPaletteRecords = 0x0C1BEFC0, kPaletteRecordBytes = 12;
    constexpr uint32_t kLibraryData = 0x0C20E180;   // palette limit (s16 +4) and palette cache pointer (+24)
    constexpr uint32_t kPaletteLimit = 4, kPaletteCache = 24, kPaletteCacheBytes = 8;
    constexpr uint32_t kPalette4 = 5, kPalette8 = 6;
    constexpr uint32_t kAllocSlot = 0x0C025230;         // tex_alloc_index() -> slot or -1
    constexpr uint32_t kLoadSlot = 0x0C024F50;          // tex_load_slot(entry, slot, argument): 1 on failure
    constexpr uint32_t kClearSlot = 0x0C025500;         // tex_slot_clear(slot)
    constexpr uint32_t kSlotAttributes = 0x0C025410;    // tex_get_slot_attr(descriptor, slot)
    constexpr uint32_t kDefaultAttributes = 0x0C0255E0; // tex_apply_default_attr(descriptor)
    constexpr uint32_t kAllocBank = 0x0C025750;         // (size code, colours) -> palette bank, negative on failure
    constexpr uint32_t kReserveBank = 0x0C025810;       // (bank, colours)
    constexpr uint32_t kCopyPalette = 0x0C028670;       // pal_copy_entries(first entry, source, colours)
    constexpr uint32_t kPartDone = 0x0C041150;          // util_noop(part)
    constexpr uint32_t kBankEntriesShift = 4;           // 16 palette entries per bank
    constexpr uint32_t kBlockColours = 16, kBlockShift = 4;
    const int32_t mode = stack_argument<int32_t>(0);
    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);

    bool loadedOne = false;
    int32_t result = 0;
    store<uint32_t>(resume, 0);
    uint32_t next = first;
    if (first == 0) {
        if (load<int32_t>(model + kModelFlags) < 0 || load<uint32_t>(model + kModelParts) == 0) return 0;
        next = model + kModelParts;
    }
    for (;;) {
        const uint32_t part = next;
        const int32_t texture = load<int32_t>(part + kPartTexture);
        next = part + kPartBytes;
        int32_t slotIndex = texture;
        if (texture >= 0) {
            const uint32_t entry = table + static_cast<uint32_t>(texture) * kTableEntryBytes;
            uint32_t reference = static_cast<uint32_t>(texture);
            if (mode == 1) reference = load<uint32_t>(entry + kEntryReference);
            const uint32_t referenceOffset = (reference + load<uint32_t>(kReferenceBase)) * kReferenceBytes;
            if (load<uint32_t>(load<uint32_t>(kReferences) + referenceOffset) == 0) {
                // The slot field is located before the allocation runs and kept pushed across it.
                const uint32_t slotField = load<uint32_t>(kReferences) + referenceOffset + 4;
                const PushedWords pushed{slotField};
                store<uint32_t>(slotField, call_game<uint32_t>(kAllocSlot));
            }
            const uint32_t uses = load<uint32_t>(kReferences) + referenceOffset;
            store<uint32_t>(uses, load<uint32_t>(uses) + 1);
            slotIndex = load<int32_t>(load<uint32_t>(kReferences) + referenceOffset + 4);
            const uint32_t slot = multiply_32(static_cast<uint32_t>(slotIndex), kSlotBytes) + load<uint32_t>(kSlots);
            if (load<uint32_t>(slot + kSlotUses) == 0) {
                // The slot is loaded from the part's own entry, not from the reference.
                const uint32_t loadEntry = table + static_cast<uint32_t>(texture) * kTableEntryBytes;
                loadedOne = true;
                result |= call_game<int32_t>(kLoadSlot, loadEntry, slotIndex,
                                             load<uint32_t>(loadEntry + kEntryLoadArgument));
                call_game(kClearSlot, slotIndex);
                store<int32_t>(slot + kSlotOwner, slotIndex);
            }
            store<uint32_t>(slot + kSlotUses, load<uint32_t>(slot + kSlotUses) + 1);
        }
        if (texture < 0) {
            store<uint32_t>(part + kPartHeader, load<uint32_t>(part + kPartHeader) | kUntextured);
            store<uint32_t>(part + kPartWord4, load<uint32_t>(part + kPartWord4) | kUntexturedWord4);
        }
        const uint32_t header = load<uint32_t>(part + kPartHeader) & kClipModeMask;
        store<uint32_t>(part + kPartHeader, header | (load<uint32_t>(kClipMode) << 16 | kHeaderBits));
        if (slotIndex >= 0) {
            call_game(kSlotAttributes, part, slotIndex);
        } else {
            call_game(kDefaultAttributes, part);
        }

        const auto format = [part] { return (load<uint32_t>(part + kDescriptorFormat) >> kFormatShift) & kFormatMask; };
        if (load<uint32_t>(kKeepPalettes) != 0) {
            const uint32_t kind = format();
            if (kind == kPalette4 || kind == kPalette8) {
                set_palette_bank(part, load<uint32_t>(part + kPartPalette));
            }
        } else {
            const uint32_t kind = format();
            const uint32_t records = load<uint32_t>(kPaletteRecords);
            const int32_t palette = load<int32_t>(part + kPartPalette);
            if (records != 0 && (kind == kPalette4 || kind == kPalette8) &&
                palette < load<int16_t>(kLibraryData + kPaletteLimit)) {
                const uint32_t paletteOffset = static_cast<uint32_t>(palette);
                const uint32_t cached =
                    load<uint32_t>(kLibraryData + kPaletteCache) + kPaletteCacheBytes * paletteOffset;
                const uint32_t record = records + kPaletteRecordBytes * paletteOffset;
                int32_t bank;
                if (load<int16_t>(cached + 4) != 0) {
                    store<int16_t>(cached + 4, static_cast<int16_t>(load<int16_t>(cached + 4) + 1));
                    bank = load<int16_t>(cached);
                } else {
                    store<int8_t>(cached + 2, load<int8_t>(record + 2));
                    const int32_t blocks =
                        static_cast<int32_t>(load<uint32_t>(record + 8) + (kBlockColours - 1)) >> kBlockShift;
                    store<int8_t>(cached + 3, static_cast<int8_t>(blocks));
                    store<int16_t>(cached + 4, 1);
                    store<int16_t>(cached + 6, static_cast<int16_t>(palette));
                    const uint32_t colours = load<uint32_t>(record + 8);
                    bank = call_game<int32_t>(kAllocBank, static_cast<int32_t>(load<int16_t>(record + 2)), colours);
                    if (bank >= 0) {
                        store<int16_t>(cached, static_cast<int16_t>(bank));
                        call_game(kReserveBank, bank, colours);
                        const uint32_t firstEntry = static_cast<uint32_t>(bank) << kBankEntriesShift;
                        call_game(kCopyPalette, firstEntry, load<uint32_t>(record + 4), colours);
                    } else {
                        bank = 0;
                    }
                }
                set_palette_bank(part, static_cast<uint32_t>(bank));
            }
        }
        call_game(kPartDone, part);

        next += load<uint32_t>(part + kPartExtraBytes);
        if (load<uint32_t>(next) == 0) {
            store<uint32_t>(resume, 0);
            break;
        }
        if (loadedOne) {
            store<uint32_t>(resume, next);
            break;
        }
    }
    return result;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02BFCC, tex_slot_acquire_ref, game::gfx::tex_slot_acquire_ref)
VS2_GAME_FUNCTION(0x0C03B200, tex_load_part_textures, game::gfx::tex_load_part_textures)
