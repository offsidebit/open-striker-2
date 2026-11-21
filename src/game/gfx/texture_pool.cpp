// The texture slot pool: 60-byte slot records (handle at +40, loaded flag at +44, owner at +56), the index table
// and the free bitmap.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSlotTable = 0x0C1BE578;    // pointer to the slot records
constexpr uint32_t kSlotCount = 0x0C1BE57C;    // number of slots (re-read on every pass, as in the original)
constexpr uint32_t kSlotBytes = 60;
constexpr uint32_t kSlotHandle = 40, kSlotLoaded = 44, kSlotOwner = 56;
constexpr int32_t kNone = -1;

}  // namespace

// Frees every loaded slot that has no handle (tex_free_slot), then marks all slots empty (no handle, not loaded,
// no owner) and clears the two pool counters.
void tex_slots_flush() {
    constexpr uint32_t kFreeSlot = 0x0C04D908;   // tex_free_slot(slot)
    constexpr uint32_t kCounterA = 0x0C1BED3C, kCounterB = 0x0C1BED34;
    constexpr uint32_t kFrameBytes = 24;         // saved r10-r14 and pr
    {
        GuestFrame frame(kFrameBytes);
        uint32_t slot = load<uint32_t>(kSlotTable);
        for (int32_t i = 0; i < load<int32_t>(kSlotCount); ++i, slot += kSlotBytes) {
            if (load<uint32_t>(slot + kSlotLoaded) != 0 && load<uint32_t>(slot + kSlotHandle) == 0) {
                call_game(kFreeSlot, slot);
            }
        }
    }
    uint32_t slot = load<uint32_t>(kSlotTable);
    for (int32_t i = 0; i < load<int32_t>(kSlotCount); ++i, slot += kSlotBytes) {
        store<int32_t>(slot + kSlotHandle, kNone);
        store<uint32_t>(slot + kSlotLoaded, 0);
        store<int32_t>(slot + kSlotOwner, kNone);
    }
    store<uint32_t>(kCounterA, 0);
    store<uint32_t>(kCounterB, 0);
}

// Flushes the slots, then (when the pool has entries) resets the 8-byte index entries - starting one entry before
// the table, as the original's loop does - to (0, -1) and clears the bitmap words.
void tex_pool_reset() {
    constexpr uint32_t kFlush = 0x0C025530;          // tex_slots_flush above
    constexpr uint32_t kEntryCount = 0x0C18A600, kIndexTable = 0x0C1ABFDC, kIndexEntryBytes = 8;
    constexpr uint32_t kBitmapWords = 0x0C18A604, kBitmap = 0x0C1ABFE0;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kFlush);
    }
    if (load<int32_t>(kEntryCount) == 0) return;
    for (int32_t i = -1; i < load<int32_t>(kEntryCount); ++i) {
        const uint32_t offset = static_cast<uint32_t>(i) * kIndexEntryBytes;
        store<uint32_t>(load<uint32_t>(kIndexTable) + offset, 0);
        store<int32_t>(load<uint32_t>(kIndexTable) + offset + 4, kNone);
    }
    for (int32_t i = 0; i < load<int32_t>(kBitmapWords); ++i) {
        store<uint32_t>(load<uint32_t>(kBitmap) + 4 * static_cast<uint32_t>(i), 0);
    }
}

// Initialises a texture header for slot `slot`: the fixed words (0xA0000009, 0, 0x4C0, 0), the slot's attributes
// (tex_get_slot_attr), a flag halfword at +20 (1 for the pixel formats 0, 2, 5 and 6 in bits
// 27-29 of +12) and the two scale floats for the size codes in bits 0-2 and 3-5 of +8 (table at 0C12A240).
void gfx_tex_header_init(uint32_t header, uint32_t slot) {
    constexpr uint32_t kControlWord = 0xA0000009, kSizeWord = 1216;
    constexpr uint32_t kGetSlotAttributes = 0x0C025410;   // tex_get_slot_attr(header, slot)
    constexpr uint32_t kScaleTable = 0x0C12A240;
    constexpr uint32_t kFrameBytes = 16;                  // saved pr and three locals
    const TextureHeader record(header);
    record.set_control_word(kControlWord);
    record.set_word_0x04(0);
    record.set_size_word(kSizeWord);
    record.set_format_word(0);
    {
        GuestFrame frame(kFrameBytes);
        call_game(kGetSlotAttributes, header, slot);
    }
    const uint32_t format = (record.format_word() >> 27) & 7;
    record.set_alpha_flag(0);
    if (format == 0 || format == 2 || format == 5 || format == 6) record.set_alpha_flag(1);
    record.set_scale_u(load<float>(kScaleTable + 4 * ((record.size_word() >> 3) & 7)));
    record.set_scale_v(load<float>(kScaleTable + 4 * (record.size_word() & 7)));
}

// Allocates the first clear bit of the texture bitmap (0C1B16E8 points at the words, 0C1B16E4 holds the number
// of bits): sets it and returns its index, or -1 when every word is full.
int32_t tex_alloc_bitmap_bit() {
    constexpr uint32_t kBitmapPointer = 0x0C1B16E8, kBitCount = 0x0C1B16E4;
    constexpr int32_t kBitsPerWord = 32;
    constexpr uint32_t kFull = 0xFFFFFFFF;
    for (int32_t word = 0; word < (load<int32_t>(kBitCount) + (kBitsPerWord - 1)) / kBitsPerWord; ++word) {
        const uint32_t offset = 4 * static_cast<uint32_t>(word);
        const uint32_t bits = load<uint32_t>(load<uint32_t>(kBitmapPointer) + offset);
        if (bits == kFull) continue;
        // A clear bit exists; the original scans for it without a bound.
        uint32_t mask = 1;
        for (int32_t bit = 0;; ++bit, mask <<= 1) {
            if ((bits & mask) == 0) {
                const uint32_t address = load<uint32_t>(kBitmapPointer) + offset;
                store<uint32_t>(address, load<uint32_t>(address) | mask);
                return word * kBitsPerWord + bit;
            }
        }
    }
    return -1;
}

// Lays out the texture index tables in the buffer at `base`: `entries` halfword slots (set to -1), then the
// bitmap of `bits` bits (cleared), then the descriptor area, each 4-byte aligned; their addresses and sizes go to
// the globals at 0C1B16DC..0C1B16EC. The display scale is reset to 640 x 480 first.
void gfx_init_bitmap(uint32_t base, int32_t bits, int32_t entries) {
    constexpr uint32_t kCurrent = 0x0C1B16D8;
    constexpr uint32_t kIndexTable = 0x0C1B16DC, kEntryCount = 0x0C1B16E0, kBitCount = 0x0C1B16E4;
    constexpr uint32_t kBitmapPointer = 0x0C1B16E8, kDescriptors = 0x0C1B16EC;
    constexpr uint32_t kSetScaleInverse = 0x0C02C7F6;   // gfx_set_scale_inv(width, height)
    constexpr float kWidth = 640.0f, kHeight = 480.0f;
    constexpr int32_t kBitsPerWord = 32;
    constexpr uint32_t kAlignMask = ~3u;
    constexpr uint32_t kFrameBytes = 20;                // saved pr and four locals
    store<int32_t>(kCurrent, -1);
    {
        GuestFrame frame(kFrameBytes);
        call_game(kSetScaleInverse, kWidth, kHeight);
    }
    store<int32_t>(kEntryCount, entries);
    store<int32_t>(kBitCount, bits);
    store<uint32_t>(kIndexTable, base);
    const uint32_t bitmap = (static_cast<uint32_t>(entries) * 2 + base + 3) & kAlignMask;
    store<uint32_t>(kBitmapPointer, bitmap);
    const uint32_t bitmapBytes = static_cast<uint32_t>((bits + (kBitsPerWord - 1)) / kBitsPerWord) << 2;
    store<uint32_t>(kDescriptors, (bitmapBytes + bitmap + 3) & kAlignMask);
    for (int32_t i = 0; i < entries; ++i) {
        store<int16_t>(load<uint32_t>(kIndexTable) + 2 * static_cast<uint32_t>(i), -1);
    }
    for (int32_t i = 0; i < (load<int32_t>(kBitCount) + (kBitsPerWord - 1)) / kBitsPerWord; ++i) {
        store<uint32_t>(load<uint32_t>(kBitmapPointer) + 4 * static_cast<uint32_t>(i), 0);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025530, tex_slots_flush, game::gfx::tex_slots_flush)
VS2_GAME_FUNCTION(0x0C025070, tex_pool_reset, game::gfx::tex_pool_reset)
VS2_GAME_FUNCTION(0x0C02D1FA, gfx_tex_header_init, game::gfx::gfx_tex_header_init)
VS2_GAME_FUNCTION(0x0C02D28E, tex_alloc_bitmap_bit, game::gfx::tex_alloc_bitmap_bit)
VS2_GAME_FUNCTION(0x0C02BEE0, gfx_init_bitmap, game::gfx::gfx_init_bitmap)
