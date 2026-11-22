// Texture bookkeeping of the graphics library: the index bitmap, the slot
// table and the entry table.
//
// All of it lives in fixed globals of the library; they are named below.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// --- Library globals ---------------------------------------------------------

// Bank id currently selected for texture allocation.
constexpr uint32_t kActiveTextureBank = 0x0C1BED3C;

// Texture index bitmap: a pointer to `kTextureBitmapWords` 32-bit words, one bit per texture index.
constexpr uint32_t kTextureBitmapPointer = 0x0C1ABFE0;
constexpr uint32_t kTextureBitmapWords = 0x0C18A604;
constexpr uint32_t kBitsPerBitmapWord = 32;

// Texture slot table: pointer to the array and its length. Slots are 60 bytes;
// +40, +44 and +56 are reset by tex_slots_setup, +48/+52 hold the two attribute
// words that tex_get_slot_attr merges into a texture descriptor.
constexpr uint32_t kSlotTablePointer = 0x0C1BE578;
constexpr uint32_t kSlotTableCount = 0x0C1BE57C;
constexpr uint32_t kSlotCounterB = 0x0C1BED34;  // cleared together with kActiveTextureBank; no other use seen here
constexpr uint32_t kSlotStride = 60;
constexpr uint32_t kSlotFieldA = 40, kSlotFieldB = 44, kSlotFieldC = 56;  // reset to -1, 0, -1
constexpr uint32_t kSlotAttrLow = 48, kSlotAttrHigh = 52;

// Default attribute words (same layout as a slot at +48/+52, at 0x0C1ABFE4 + 48).
constexpr uint32_t kDefaultAttrBlock = 0x0C1ABFE4;

// Texture descriptor words that receive the slot attributes.
constexpr uint32_t kDescriptorLow = 8, kDescriptorHigh = 12;
constexpr uint32_t kDescriptorLowKeep = 0xFFFFFFC0u;   // low word: the low 6 bits are replaced
constexpr uint32_t kDescriptorHighKeep = 0xF8000000u;  // high word (default path): the low 27 bits are replaced

// Entry table header (count and table pointer) and a second small block that is zeroed at setup.
constexpr uint32_t kEntryTableHeader = 0x0C20E180;
constexpr uint32_t kEntryTableCountHalf = 4;
constexpr uint32_t kEntryTablePointer = 24;
constexpr uint32_t kEntrySize = 8;
constexpr uint32_t kEntryBlockToClear = 0x0C1AC020;  // four halfwords
constexpr uint32_t kEntryBlockHalfwords = 4;

// Context pointer for texture allocation.
constexpr uint32_t kTextureAllocContext = 0x0C18A60C;

}  // namespace

// Selects the bank used by later texture allocations.
void tex_set_active_bank(uint32_t bank) { store<uint32_t>(kActiveTextureBank, bank); }

// Finds the first clear bit of the texture bitmap, sets it and returns its index; -1 when the bitmap is full.
int32_t tex_alloc_index() {
    const int32_t words = load<int32_t>(kTextureBitmapWords);
    for (int32_t word = 0; word < words; ++word) {
        const uint32_t wordAddress = load<uint32_t>(kTextureBitmapPointer) + 4 * word;
        const uint32_t bits = load<uint32_t>(wordAddress);
        if (bits == 0xFFFFFFFFu) continue;
        uint32_t mask = 1;
        int32_t bit = 0;
        while (bits & mask) {
            mask <<= 1;
            ++bit;
        }
        store<uint32_t>(wordAddress, load<uint32_t>(wordAddress) | mask);
        return word * static_cast<int32_t>(kBitsPerBitmapWord) + bit;
    }
    return -1;
}

// Clears the bitmap bit of a texture index (negative indices are ignored).
void tex_free_index(int32_t index) {
    if (index < 0) return;
    const uint32_t mask = 1u << (index & (kBitsPerBitmapWord - 1));
    const uint32_t wordAddress = load<uint32_t>(kTextureBitmapPointer) + 4 * (index >> 5);
    store<uint32_t>(wordAddress, load<uint32_t>(wordAddress) & ~mask);
}

// Maps a power-of-two texture size 8..1024 to its code 0..7; any other value is returned unchanged.
int32_t tex_size_to_code(uint32_t size) {
    constexpr uint32_t kSmallest = 8, kLargest = 1024;
    if (size < kSmallest || size > kLargest || (size & (size - 1)) != 0) return static_cast<int32_t>(size);
    int32_t code = 0;
    for (uint32_t s = kSmallest; s < size; s <<= 1) ++code;
    return code;
}

// Merges the attribute words of slot `slot` into the texture descriptor at `descriptor`:
// the low word keeps its upper 26 bits, the high word is replaced.
void tex_get_slot_attr(uint32_t descriptor, uint32_t slot) {
    const uint32_t entry = load<uint32_t>(kSlotTablePointer) + slot * kSlotStride;
    const uint32_t low = load<uint32_t>(descriptor + kDescriptorLow) & kDescriptorLowKeep;
    const uint32_t attrHigh = load<uint32_t>(entry + kSlotAttrHigh);
    const uint32_t attrLow = load<uint32_t>(entry + kSlotAttrLow);
    store<uint32_t>(descriptor + kDescriptorLow, low | attrLow);
    store<uint32_t>(descriptor + kDescriptorHigh, attrHigh);
}

// Registers the slot table (`count` slots of 60 bytes) and marks every slot unused.
void tex_slots_setup(uint32_t table, int32_t count) {
    store<uint32_t>(kSlotTablePointer, table);
    store<int32_t>(kSlotTableCount, count);
    store<uint32_t>(kSlotCounterB, 0);
    store<uint32_t>(kActiveTextureBank, 0);
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t slot = table + kSlotStride * i;
        store<int32_t>(slot + kSlotFieldA, -1);
        store<int32_t>(slot + kSlotFieldB, 0);
        store<int32_t>(slot + kSlotFieldC, -1);
    }
}

// Loads a texture into slot `slot`: allocates its video memory from the texture header (format halfwords +0/+2,
// size word +4; the allocator's status, 0 for success, goes to the slot's +40) and on success passes the data to
// kmLoadTexture - unless the optional source hook at 0C18A608 (nothing in the game installs one) supplies other
// data for the header. Counts every call in kSlotCounterB. Returns 1 when the allocation failed, else 0.
int32_t tex_load_slot(uint32_t header, uint32_t slot, uint32_t data) {
    constexpr uint32_t kFrameBytes = 24;   // r14, r13, pr, macl and two locals
    constexpr uint32_t kAllocByFormat = 0x0C04D28C;   // tex_alloc_by_format(slot, format, kind, size): status
    constexpr uint32_t kLoadTexture = 0x0C04D4DA;     // kmLoadTexture(slot, data, 0, 0)
    constexpr uint32_t kSourceHook = 0x0C18A608;      // word: optional hook(header) -> replacement data or 0
    constexpr uint32_t kHeaderFormat = 0, kHeaderKind = 2, kHeaderSize = 4;
    SavedMacl savedMacl;   // the original pushes MACL around its multiplication
    GuestFrame frame(kFrameBytes);
    const uint32_t slotOffset = multiply_32(slot, kSlotStride);
    const uint32_t entry = load<uint32_t>(kSlotTablePointer) + slotOffset;
    store<uint32_t>(kSlotCounterB, load<uint32_t>(kSlotCounterB) + 1);
    const int16_t format = load<int16_t>(header + kHeaderFormat), kind = load<int16_t>(header + kHeaderKind);
    const uint32_t size = load<uint32_t>(header + kHeaderSize);
    const uint32_t status = call_game<uint32_t>(kAllocByFormat, entry, format, kind, size);
    store<uint32_t>(entry + kSlotFieldA, status);
    if (status != 0) return 1;

    const uint32_t hook = load<uint32_t>(kSourceHook);
    if (hook != 0) {
        const uint32_t replacement = call_game<uint32_t>(hook, header);
        if (replacement != 0) data = replacement;
    }
    call_game(kLoadTexture, load<uint32_t>(kSlotTablePointer) + slotOffset, data, 0u, 0u);
    return 0;
}

// Builds a slot's two attribute words from its size, format and flags, in the layout of the PVR's polygon words:
// +48 gets the size codes as the TSP word's low six bits (width code << 3 | height code), +52 the texture
// control word - mip-mapped (flag bit 0 -> bit 31), VQ compressed (flag bit 3 -> bit 30), the pixel format bits
// 27..29 of +8, non-twiddled scan order (bit 26, set when flag bit 2 is clear), stride select (flag bit 4 -> bit 25)
// and the texture address in 8-byte units.
void tex_slot_compute_regs(uint32_t slot) {
    constexpr uint32_t kFormat = 8, kWidth = 12, kHeight = 16, kFlags = 24, kTextureAddress = 28;
    constexpr uint32_t kFlagMipmap = 1, kFlagTwiddled = 4, kFlagVq = 8, kFlagStride = 16;
    constexpr uint32_t kPixelFormatBits = 0x38000000;
    // A size that is not a power of two 8..1024 passes through unchanged; the shift keeps whatever it brings.
    const uint32_t widthCode = static_cast<uint32_t>(tex_size_to_code(load<uint32_t>(slot + kWidth)));
    const uint32_t heightCode = static_cast<uint32_t>(tex_size_to_code(load<uint32_t>(slot + kHeight)));
    store<uint32_t>(slot + kSlotAttrLow, (widthCode << 3) | heightCode);

    const uint32_t flags = load<uint32_t>(slot + kFlags);
    uint32_t control = (flags & kFlagMipmap) << 31;
    control |= (flags & kFlagVq) << 27;
    control |= load<uint32_t>(slot + kFormat) & kPixelFormatBits;
    control |= (~flags & kFlagTwiddled) << 24;
    control |= (flags & kFlagStride) << 21;
    control |= load<uint32_t>(slot + kTextureAddress) >> 3;
    store<uint32_t>(slot + kSlotAttrHigh, control);
}

// Same merge as tex_get_slot_attr, but from the default attribute block, and
// the high word keeps its upper 5 bits.
void tex_apply_default_attr(uint32_t descriptor) {
    const uint32_t low = load<uint32_t>(descriptor + kDescriptorLow) & kDescriptorLowKeep;
    const uint32_t high = load<uint32_t>(descriptor + kDescriptorHigh) & kDescriptorHighKeep;
    store<uint32_t>(descriptor + kDescriptorLow, low | load<uint32_t>(kDefaultAttrBlock + kSlotAttrLow));
    store<uint32_t>(descriptor + kDescriptorHigh, high | load<uint32_t>(kDefaultAttrBlock + kSlotAttrHigh));
}

// Registers an entry table of `count` 8-byte entries at `table`, marks every entry free and clears the small
// block at kEntryBlockToClear.
void tex_entry_table_init(uint32_t table, uint32_t count) {
    constexpr uint16_t kFree = 0xFFFF;
    store<uint32_t>(kEntryTableHeader + kEntryTablePointer, table);
    store<uint16_t>(kEntryTableHeader + kEntryTableCountHalf, static_cast<uint16_t>(count));
    for (uint32_t entry = table; count != 0; --count, entry += kEntrySize) {
        const TextureEntry record(entry);
        record.set_link_0x06(kFree);
        record.set_link_0x00(kFree);
        record.set_byte_0x02(0xFF);
        record.set_half_0x04(0);
        record.set_byte_0x03(0);
    }
    for (uint32_t i = 0; i < kEntryBlockHalfwords; ++i) store<uint16_t>(kEntryBlockToClear + 2 * i, 0);
}

// Stores the context pointer used by texture allocation.
void tex_set_alloc_context(uint32_t context) { store<uint32_t>(kTextureAllocContext, context); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0250D0, tex_set_active_bank, game::gfx::tex_set_active_bank)
VS2_GAME_FUNCTION(0x0C025230, tex_alloc_index, game::gfx::tex_alloc_index)
VS2_GAME_FUNCTION(0x0C0252B0, tex_free_index, game::gfx::tex_free_index)
VS2_GAME_FUNCTION(0x0C024F50, tex_load_slot, game::gfx::tex_load_slot)
VS2_GAME_FUNCTION(0x0C025370, tex_size_to_code, game::gfx::tex_size_to_code)
VS2_GAME_FUNCTION(0x0C025410, tex_get_slot_attr, game::gfx::tex_get_slot_attr)
VS2_GAME_FUNCTION(0x0C025440, tex_slots_setup, game::gfx::tex_slots_setup)
VS2_GAME_FUNCTION(0x0C025470, tex_slot_compute_regs, game::gfx::tex_slot_compute_regs)
VS2_GAME_FUNCTION(0x0C0255E0, tex_apply_default_attr, game::gfx::tex_apply_default_attr)
VS2_GAME_FUNCTION(0x0C025630, tex_entry_table_init, game::gfx::tex_entry_table_init)
VS2_GAME_FUNCTION(0x0C0258D0, tex_set_alloc_context, game::gfx::tex_set_alloc_context)
