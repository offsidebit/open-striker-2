// Asset info records (0x50 bytes) and the asset index remap tables.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kMemSetBytes = 0x0C03CE68;   // memset(dst, value, count)
constexpr uint32_t kInfoSize = 0x50;
constexpr int32_t kInfoDefaultA = 2;
constexpr int32_t kInfoDefaultB = 0x405;

constexpr uint32_t kIndexTablePointer = 0x0C3623E0;  // word: address of the 16-bit index table
constexpr uint32_t kRemapTablePointer = 0x0C3623F0;  // word: address of the remap table (6-byte entries)
constexpr uint32_t kRemapFlag = 0x4000;              // index bit: look the index up in the remap table
constexpr uint32_t kRemapIndexMask = 0x3FFF;
constexpr uint32_t kRemapEntrySize = 6;
constexpr uint32_t kIndexReservedBits = 0xC000;      // indices with either bit set are rejected
constexpr uint32_t kInvalidEntry = 0xFFFF;

// Texture size table: 4-byte entries, two signed halfwords (width, height) in units of 8 pixels.
constexpr uint32_t kSizeTablePointer = 0x0C3623E8;
constexpr uint32_t kPixelsPerUnitShift = 3;

// Sprite rectangle filled by asset_get_rect (one shared record).
constexpr uint32_t kRect = 0x0C3623F8;

constexpr uint32_t kIndexCountWord = 0x0C3623E4;     // word: entries in the index table
constexpr uint32_t kSizeTableCount = 0x0C3623EC;     // word: entries in the size table
constexpr uint32_t kRemapTableCount = 0x0C3623F4;    // word: entries in the remap table

// The asset loader's table (one word per asset id, handed to the device's open function; see asset_load.cpp),
// its entry count and the loader's status words.
constexpr uint32_t kNameTableA = 0x0C36232C;
constexpr uint32_t kNameTableB = 0x0C362330;         // entry count of the table above
constexpr uint32_t kLoadAreaEnd = 0x0C362334;        // word: end of the area assets are loaded into
constexpr uint32_t kLoaderWord850 = 0x0C1AA850;
constexpr uint32_t kLoaderStatus = 0x0C1AA854;       // asset_load's wait mode; -2 (plain waits) for a new table
constexpr uint32_t kLoaderFloat858 = 0x0C1AA858;
constexpr int32_t kLoaderStatusFresh = -2;
constexpr int32_t kAreaAlignment = 2048;

// Texture descriptor shared by the texture-list helpers below (20 bytes).
constexpr uint32_t kTextureDescriptor = 0x0C1AA85C;

constexpr uint32_t kSetActiveBank = 0x0C0250D0;      // tex_set_active_bank(bank)
constexpr uint32_t kTexBindAll = 0x0C02C308;         // gfx_tex_bind_all(descriptor, argument)
constexpr uint32_t kTexQueryAll = 0x0C02C474;        // gfx_tex_query_all(descriptor)
constexpr uint32_t kTexReleaseAll = 0x0C02C756;      // gfx_tex_release_all(descriptor, argument)
constexpr uint32_t kGdErrorCode = 0x0C1224DE;        // gd_get_error_code()
constexpr uint32_t kRelocateChild = 0x0C123B76;      // (child, address)
constexpr uint32_t kEntryStatus = 0x0C123930;        // relocate_asset_block(entry)
constexpr uint32_t kReleasePart = 0x0C03B7A0;        // releases the textures of a model part
constexpr uint32_t kFreeMemory = 0x0C03CAA0;         // frees a plain memory block
constexpr uint32_t kStatusRelocatable = 0xFF000001;  // entry status that still allows relocation
constexpr uint32_t kLookupIndex = 0x0C123D88;        // asset_lookup_index
constexpr uint32_t kIndexSet = 0x0C123E12;           // asset_index_set
constexpr uint32_t kIndexClear = 0x0C123E2C;         // asset_index_clear

constexpr uint32_t kChainTermOffset = 24;   // word in each chain record; 0 ends the chain
constexpr uint32_t kChainScaleOffset = 40;  // float relative to the record word above
constexpr uint32_t kChainSizeOffset = 76;   // word relative to the record word above
constexpr uint32_t kChainRecordHeader = 80; // the next record follows the size word's bytes after this

}  // namespace

// Builds an output record from a source record: the halfword at +32 widened
// to a word, three zeros, two copied floats and four products/sums of the
// source's first six floats. Source words that are re-read after output
// stores (+16, +20) are read again in the original order.
void asset_fill_info(uint32_t source_address, uint32_t output_address) {
    const SpriteSource source(source_address);
    const SpriteInfoOutput output(output_address);
    const float zero = 0.0f;
    output.set_texture(source.texture());
    output.set_zero_12(zero);
    output.set_zero_8(zero);
    output.set_zero_4(zero);
    output.set_copy_x(source.copy_x());
    output.set_copy_y(source.copy_y());
    const float a = source.a();
    const float b = source.b();
    const float c = source.c();
    const float d = source.d();
    float scale = source.scale_x();
    output.set_width_scaled(a * scale);
    scale = source.scale_y();
    const float a_plus_c = a + c;
    output.set_height_scaled(b * scale);
    const float b_plus_d = b + d;
    scale = source.scale_x();
    output.set_right_scaled(a_plus_c * scale);
    scale = source.scale_y();
    output.set_bottom_scaled(b_plus_d * scale);
}

// Clears an info record and sets its defaults.
void asset_init_info(uint32_t info_address) {
    const AssetInfo info(info_address);
    GuestFrame frame(8);  // saved r14 and pr
    call_game<uint32_t>(kMemSetBytes, info_address, 0u, kInfoSize);
    info.set_scale(1.0f);
    info.set_word_a(kInfoDefaultA);
    info.set_word_b(kInfoDefaultB);
}

// Stores three floats at +4, +8, +12.
void asset_set_vector(uint32_t record, float x, float y, float z) {
    AssetInfo(record).set_vector(x, y, z);
}

// Stores two words at +40/+48/+52 and a float at +44 (fields of an info record).
void asset_set_info_fields(uint32_t info_address, uint32_t word_a, uint32_t word_b, uint32_t word_c, float scale) {
    const AssetInfo info(info_address);
    info.set_word_40(word_a);
    info.set_scale(scale);
    info.set_word_a(word_b);
    info.set_word_b(word_c);
}

// An index with kRemapFlag set is replaced by the signed halfword found at
// that (masked) position of the 6-byte-entry remap table; otherwise it is
// returned unchanged (all 32 bits, as the original does).
uint32_t asset_resolve_index(uint32_t index) {
    if ((index & 0xFFFF & kRemapFlag) == 0) return index;
    const uint32_t masked = (index & kRemapIndexMask) & 0xFFFF;
    const uint32_t entry = masked * kRemapEntrySize + load<uint32_t>(kRemapTablePointer);
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry)));
}

// Index table lookup after remapping; 0 for an empty (0 or 0xFFFF) entry.
int asset_lookup_index(uint32_t index) {
    const uint32_t resolved = asset_resolve_index(index) & 0xFFFF;
    const int16_t value = load<int16_t>(load<uint32_t>(kIndexTablePointer) + 2 * resolved);
    if (value == 0) return 0;
    if ((static_cast<uint32_t>(value) & 0xFFFF) == kInvalidEntry) return 0;
    return value;
}

// Stores the index itself in its slot; -1 when reserved bits 14/15 are set.
int asset_index_set(uint32_t index) {
    const uint32_t slot = index & 0xFFFF;
    if ((slot & kIndexReservedBits) != 0) return -1;
    store<uint16_t>(load<uint32_t>(kIndexTablePointer) + 2 * slot, static_cast<uint16_t>(index));
    return 0;
}

// Clears an index slot; -1 when reserved bits 14/15 are set.
int asset_index_clear(uint32_t index) {
    const uint32_t slot = index & 0xFFFF;
    if ((slot & kIndexReservedBits) != 0) return -1;
    store<uint16_t>(load<uint32_t>(kIndexTablePointer) + 2 * slot, 0);
    return 0;
}

// Describes the sprite `index` in the shared rectangle record and returns its address. A remapped index
// (kRemapFlag) names a 6-byte entry: texture index, then x, y, width, height bytes in 8-pixel units; a plain
// index is a whole texture, sized by the size table. Every unit value is widened to 16 bits before scaling.
// The width/height in UV units are computed from the stored floats, re-read from the record.
uint32_t asset_get_rect(uint32_t index) {
    uint32_t texture = index;
    uint32_t x, y, width, height;
    if ((index & 0xFFFF & kRemapFlag) != 0) {
        const uint32_t masked = kRemapIndexMask & index & 0xFFFF;
        const uint32_t entry = masked * kRemapEntrySize + load<uint32_t>(kRemapTablePointer);
        texture = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry)));
        x = load<uint8_t>(entry + 2);
        y = load<uint8_t>(entry + 3);
        width = load<uint8_t>(entry + 4);
        height = load<uint8_t>(entry + 5);
    } else {
        const uint32_t size = load<uint32_t>(kSizeTablePointer) + (index & 0xFFFF) * 4;
        x = 0;
        y = 0;
        width = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(size)));
        height = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(size + 2)));
    }
    const auto pixels = [](uint32_t units) {
        return static_cast<float>(static_cast<int32_t>((units & 0xFFFF) << kPixelsPerUnitShift));
    };
    const SpriteRect rect(kRect);
    rect.set_texture(static_cast<uint16_t>(texture));
    rect.set_x(pixels(x));
    rect.set_y(pixels(y));
    rect.set_width(pixels(width));
    rect.set_height(pixels(height));

    // The texture's own size; here the scaled value is truncated to 16 bits.
    const uint32_t size = load<uint32_t>(kSizeTablePointer) + (texture & 0xFFFF) * 4;
    const uint32_t texWidth = ((load<uint16_t>(size) & 0xFFFFu) << kPixelsPerUnitShift) & 0xFFFF;
    const uint32_t texHeight = ((load<uint16_t>(size + 2) & 0xFFFFu) << kPixelsPerUnitShift) & 0xFFFF;
    const float inverseWidth = 1.0f / static_cast<float>(static_cast<int32_t>(texWidth));
    const float inverseHeight = 1.0f / static_cast<float>(static_cast<int32_t>(texHeight));
    rect.set_inverse_tex_width(inverseWidth);
    rect.set_inverse_tex_height(inverseHeight);
    rect.set_width_uv(rect.width() * rect.inverse_tex_width());
    rect.set_height_uv(rect.height() * rect.inverse_tex_height());
    return kRect;
}

// Installs the loader's name tables and load area end, clears its status words and marks the status fresh
// (a tail call into engine_word_0c1aa854_set in the original).
void asset_load_table(uint32_t table_a, uint32_t table_b, uint32_t area_end) {
    store<uint32_t>(kNameTableA, table_a);
    store<uint32_t>(kNameTableB, table_b);
    store<uint32_t>(kLoadAreaEnd, area_end);
    store<uint32_t>(kLoaderWord850, 0);
    store<float>(kLoaderFloat858, 0.0f);
    store<int32_t>(kLoaderStatus, kLoaderStatusFresh);
}

// Start of a block of `bytes` placed below the end of the load area: end - bytes - 2049, rounded down to a
// multiple of 2048.
uint32_t asset_area_start_for(uint32_t bytes) {
    return (load<uint32_t>(kLoadAreaEnd) - bytes + static_cast<uint32_t>(-(kAreaAlignment + 1))) &
           static_cast<uint32_t>(-kAreaAlignment);
}

// Installs the 16-bit index table (`bytes` long) and clears it.
void asset_init_index(uint32_t table, uint32_t bytes) {
    store<uint32_t>(kIndexTablePointer, table);
    const uint32_t count = bytes >> 1;
    store<uint32_t>(kIndexCountWord, count);
    for (int32_t left = static_cast<int32_t>(count); left > 0; --left, table += 2) store<uint16_t>(table, 0);
}

void asset_set_size_table(uint32_t table, uint32_t count) {
    store<uint32_t>(kSizeTablePointer, table);
    store<uint32_t>(kSizeTableCount, count);
}

void asset_set_remap_table(uint32_t table, uint32_t count) {
    store<uint32_t>(kRemapTablePointer, table);
    store<uint32_t>(kRemapTableCount, count);
}

// Re-queries the textures of every bank in use: bank 0 first, then each index entry from 1 that is neither
// empty nor 0xFFFF.
void asset_requery_banks() {
    constexpr uint32_t kSavedBytes = 28;
    GuestFrame frame(kSavedBytes);
    call_game<void>(kSetActiveBank, 0u);
    call_game<void>(kTexQueryAll, kTextureDescriptor);
    for (int32_t index = 1; index < load<int32_t>(kIndexCountWord); ++index) {
        const uint16_t entry = load<uint16_t>(load<uint32_t>(kIndexTablePointer) + 2 * static_cast<uint32_t>(index));
        if (entry == 0 || entry == kInvalidEntry) continue;
        call_game<void>(kSetActiveBank, static_cast<uint32_t>(index));
        call_game<void>(kTexQueryAll, kTextureDescriptor);
    }
}

// Binds the textures of asset `index` described by `descriptor` (its data `offset` bytes further on) and
// records the index; -1 when the index has a reserved bit set or is already in use. When the disc reports an
// error the descriptor is relocated first. Returns the bind result, or the index_set result after a
// successful bind.
int32_t asset_bind(uint32_t index, uint32_t descriptor, uint32_t offset, uint32_t argument) {
    constexpr uint32_t kSavedBytes = 28;  // four registers, the return address and two locals
    GuestFrame frame(kSavedBytes);
    store<uint32_t>(frame[4], offset);
    store<uint32_t>(frame[0], argument);
    const uint32_t bank = index & 0xFFFF;
    if ((kIndexReservedBits & bank) != 0) return -1;
    if ((call_game<uint32_t>(kLookupIndex, index) & 0xFFFF) != 0) return -1;
    const TextureDescriptor source(descriptor);
    const TextureDescriptor shared(kTextureDescriptor);
    shared.set_half_0(source.half_0());
    shared.set_half_2(source.half_2());
    shared.set_word_4(source.word_4());
    shared.set_data_address(source.data_address() + load<uint32_t>(frame[4]));
    shared.set_word_12(source.word_12());
    if (call_game<uint32_t>(kGdErrorCode) != 0) {
        call_game<void>(kRelocateChild, descriptor, shared.data_address());
    }
    call_game<void>(kSetActiveBank, bank);
    int32_t result = call_game<int32_t>(kTexBindAll, kTextureDescriptor, load<uint32_t>(frame[0]));
    if (result == 0) result = call_game<int32_t>(kIndexSet, index);
    return result;
}

// Releases the textures of asset `index` and clears its index entry; -1 when the index has a reserved bit set
// or is not in use.
int32_t asset_unbind(uint32_t index, uint32_t argument) {
    constexpr uint32_t kSavedBytes = 16;  // two registers, the return address and a local
    GuestFrame frame(kSavedBytes);
    store<uint32_t>(frame[0], argument);
    const uint32_t bank = index & 0xFFFF;
    if ((kIndexReservedBits & bank) != 0) return -1;
    if ((call_game<uint32_t>(kLookupIndex, index) & 0xFFFF) == 0) return -1;
    call_game<void>(kSetActiveBank, bank);
    call_game<void>(kTexReleaseAll, kTextureDescriptor, load<uint32_t>(frame[0]));
    return call_game<int32_t>(kIndexClear, index);
}

// Frees an entry's parts when it holds a bank (+32) or a second id (+34): each of the +12 parts listed at +16
// is released as a textured model part (flag bit 0 of its +4 word) or freed as plain memory; then both ids
// are cleared. Like the original, leaves its stack pointer (below the saved registers) as the result.
uint32_t asset_free_entry(uint32_t entry_address) {
    constexpr uint32_t kSavedBytes = 32;
    GuestFrame frame(kSavedBytes);
    const AssetBlock entry(entry_address);
    if ((entry.bank() | entry.sub_bank()) != 0) {
        call_game<void>(kSetActiveBank, entry.bank());
        const uint32_t parts = entry.table();
        for (int32_t i = 0; i < static_cast<int32_t>(entry.part_count()); ++i) {
            const uint32_t slot = parts + 4 * static_cast<uint32_t>(i);
            if ((AssetPart(load<uint32_t>(slot)).flags_or_memory() & 1) != 0) {
                call_game<void>(kReleasePart, load<uint32_t>(slot));
            } else {
                call_game<void>(kFreeMemory, AssetPart(load<uint32_t>(slot)).flags_or_memory());
            }
        }
        entry.clear_sub_bank();
        entry.clear_bank();
    }
    return frame[0];
}

// After a disc error, relocates the +14 children of an entry (16-byte records listed from +20) by `offset`,
// unless the entry's status says otherwise.
void asset_relocate_children(uint32_t entry_address, uint32_t offset) {
    constexpr uint32_t kSavedBytes = 20;  // three registers, the return address and a local
    GuestFrame frame(kSavedBytes);
    store<uint32_t>(frame[0], offset);
    if (call_game<uint32_t>(kGdErrorCode) == 0) return;
    const uint32_t status = call_game<uint32_t>(kEntryStatus, entry_address);
    if (status != 0 && status != kStatusRelocatable) return;
    const AssetBlock entry(entry_address);
    const uint32_t children = entry.sub_entries();
    for (int32_t i = 0; i < static_cast<int32_t>(entry.sub_entry_count()); ++i) {
        const uint32_t child = children + (static_cast<uint32_t>(i) << 4);
        call_game<void>(kRelocateChild, child, AssetSubEntry(child).data_offset() + load<uint32_t>(frame[0]));
    }
}

// Walks a chain of variable-size records starting at +24 of `head` until a
// zero word and sets a float field of each to 1.0. The next record is at
// (record + 80 + the size word at +76).
void asset_chain_reset_scales(uint32_t head) {
    uint32_t record = head + kChainTermOffset;
    while (load<uint32_t>(record) != 0) {
        store<float>(record + kChainScaleOffset, 1.0f);
        record = load<uint32_t>(record + kChainSizeOffset) + (record + kChainRecordHeader);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C124044, asset_fill_info, game::engine::asset_fill_info)
VS2_GAME_FUNCTION(0x0C1240D8, asset_init_info, game::engine::asset_init_info)
VS2_GAME_FUNCTION(0x0C1240BE, asset_info_set_vec3, game::engine::asset_set_vector)
VS2_GAME_FUNCTION(0x0C1240CC, asset_info_set_fields, game::engine::asset_set_info_fields)
VS2_GAME_FUNCTION(0x0C123D66, asset_resolve_index, game::engine::asset_resolve_index)
VS2_GAME_FUNCTION(0x0C123D88, asset_lookup_index, game::engine::asset_lookup_index)
VS2_GAME_FUNCTION(0x0C123E12, asset_index_set, game::engine::asset_index_set)
VS2_GAME_FUNCTION(0x0C123E2C, asset_index_clear, game::engine::asset_index_clear)
VS2_GAME_FUNCTION(0x0C123B00, asset_chain_reset_scales, game::engine::asset_chain_reset_scales)
VS2_GAME_FUNCTION(0x0C123F3C, asset_get_rect, game::engine::asset_get_rect)
VS2_GAME_FUNCTION(0x0C122F40, asset_load_table, game::engine::asset_load_table)
VS2_GAME_FUNCTION(0x0C122F5C, engine_asset_area_start_for, game::engine::asset_area_start_for)
VS2_GAME_FUNCTION(0x0C123D30, asset_init_index, game::engine::asset_init_index)
VS2_GAME_FUNCTION(0x0C123D52, asset_set_entry_table, game::engine::asset_set_size_table)
VS2_GAME_FUNCTION(0x0C123D5C, asset_set_record_table, game::engine::asset_set_remap_table)
VS2_GAME_FUNCTION(0x0C123DB8, engine_asset_requery_banks, game::engine::asset_requery_banks)
VS2_GAME_FUNCTION(0x0C123E7A, engine_asset_bind, game::engine::asset_bind)
VS2_GAME_FUNCTION(0x0C123EFA, engine_asset_unbind, game::engine::asset_unbind)
VS2_GAME_FUNCTION(0x0C1238B2, asset_free_entry, game::engine::asset_free_entry)
VS2_GAME_FUNCTION(0x0C123B22, engine_asset_relocate_children, game::engine::asset_relocate_children)
