// Asset groups: tables of 20-byte entries naming assets that are loaded,
// bound to the index table and released together.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kGroupTable = 0x0C199188;          // 12-byte group records
constexpr uint32_t kGroupStride = 12;
constexpr uint32_t kGroupModeWord = 0;                // word: display mode set while the group is loaded
constexpr uint32_t kGroupEntriesPointer = 8;          // word: address of the entry array
constexpr uint32_t kEntryStride = 20;
constexpr uint32_t kEntryEndMarker = 255;             // first word of the terminating entry
constexpr uint32_t kEntryIndex = 4;                   // halfword: asset index
constexpr uint32_t kEntryOffset = 8;                  // word: descriptor/file offset
constexpr uint32_t kEntryExtra = 12;                  // word: address of an extra record (0 when none)
constexpr uint32_t kEntryExtraData = 16;              // start of the extra data inside the entry
constexpr uint32_t kExtraHeaderA = 4;                 // words in the extra record
constexpr uint32_t kExtraHeaderB = 8;

constexpr uint32_t kSlotTable = 0x0C194D34;           // 12-byte slot records, halfword asset index first
constexpr uint32_t kSlotStride = 12;

constexpr uint32_t kBindBase = 0x0C2D8268;            // word: offset passed when binding entries

constexpr uint32_t kLookupIndex = 0x0C123D88;
constexpr uint32_t kUnbindIndex = 0x0C123EFA;
constexpr uint32_t kBindIndex = 0x0C123E7A;
constexpr uint32_t kSetMode = 0x0C114E72;
constexpr uint32_t kReleaseHandles = 0x0C0A85F0;
constexpr uint32_t kConvertExtraData = 0x0C114E7A;    // (entry extra value * 16, header word A, header word B)
constexpr uint32_t kAssetLoad = 0x0C122F6C;
constexpr uint32_t kGroupLoadEntry = 0x0C0EC4C6;

constexpr uint32_t kBaseWord = 0x0C2B956C;            // word: aligned base of the loaded asset block
constexpr uint32_t kBaseSource = 0x0C29EC89;
constexpr uint32_t kBaseAlignMask = 0xFFFFFFE0;
constexpr uint32_t kAssetFileA = 0x0C1A27B0;          // words: file handles of the four asset files
constexpr uint32_t kAssetFileB = 0x0C1A27B4;
constexpr uint32_t kBlockBOffset = 768;
constexpr uint32_t kBlockCOffset = 22272;
constexpr uint32_t kRelocateBlock = 0x0C10D47E;
constexpr uint32_t kLoadedAssetsRecord = 0x0C2D8198;
constexpr uint32_t kLoadedFileA = 188;
constexpr uint32_t kLoadedFileB = 192;
constexpr uint32_t kLangPackFile = 0x0C1993B0;
constexpr uint32_t kLangPackFileOffset = 4;           // word in the file record: argument for the loader
constexpr uint32_t kLangPackGroup = 46;
constexpr uint32_t kLanguageByte = 0x0C2DB4B4;
constexpr uint32_t kLoadBufferWord = 0x0C2D8268;

uint32_t group_record(uint32_t group) { return kGroupTable + group * kGroupStride; }

bool is_resident(uint32_t entry) {
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry + kEntryIndex)));
    return (call_game<uint32_t>(kLookupIndex, index) & 0xFFFF) != 0;
}

}  // namespace

// Releases the asset behind slot `slot` when it is resident (tail call into
// the unbind routine); otherwise 0.
uint32_t release_slot(uint32_t slot) {
    const uint32_t record = kSlotTable + slot * kSlotStride;
    {
        GuestFrame frame(8);
        const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record)));
        if ((call_game<uint32_t>(kLookupIndex, index) & 0xFFFF) == 0) return 0;
    }
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record)));
    return tail_call_game<uint32_t>(kUnbindIndex, index, 0u);
}

// Releases entry `entry` of group `group` when its asset is resident.
uint32_t release_group_entry(uint32_t group, uint32_t entry) {
    uint32_t record;
    {
        GuestFrame frame(16);
        const uint32_t entries = load<uint32_t>(group_record(group) + kGroupEntriesPointer);
        record = entries + entry * kEntryStride;
        if (!is_resident(record)) return 0;
    }
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kEntryIndex)));
    return tail_call_game<uint32_t>(kUnbindIndex, index, 0u);
}

// Releases every resident entry of a group, up to the terminating entry.
void release_group(uint32_t group) {
    GuestFrame frame(28);
    const uint32_t entries = load<uint32_t>(group_record(group) + kGroupEntriesPointer);
    for (uint32_t i = 0; load<uint32_t>(entries + i * kEntryStride) != kEntryEndMarker; ++i) {
        const uint32_t record = entries + i * kEntryStride;
        if (is_resident(record)) {
            const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kEntryIndex)));
            call_game<uint32_t>(kUnbindIndex, index, 0u);
        }
    }
}

// Binds one entry's asset (loading it, retrying once after releasing model
// handles when the first attempt fails) and converts its extra data.
// Returns the last bind result (negative on failure).
int32_t load_group_entry(uint32_t group, uint32_t entry) {
    GuestFrame frame(24);
    int32_t result = 0;
    const uint32_t record_pointer = group_record(group);
    call_game<void>(kSetMode, load<uint32_t>(record_pointer + kGroupModeWord));
    const uint32_t entries = load<uint32_t>(record_pointer + kGroupEntriesPointer);
    const uint32_t record = entries + entry * kEntryStride;
    if (!is_resident(record)) {
        const auto bind = [&]() {
            const uint32_t extra = load<uint32_t>(record + kEntryExtra) != 0 ? record + kEntryExtraData : 0u;
            const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kEntryIndex)));
            return static_cast<int32_t>(call_game<uint32_t>(
                kBindIndex, index, load<uint32_t>(record + kEntryOffset), load<uint32_t>(kBindBase), extra));
        };
        result = bind();
        if (result < 0) {
            call_game<void>(kReleaseHandles);
            result = bind();
            if (result < 0) return result;
        }
    }
    if (load<uint32_t>(record + kEntryExtra) != 0) {
        const uint32_t extra = load<uint32_t>(record + kEntryExtra);
        call_game<void>(kConvertExtraData, load<uint32_t>(record + kEntryExtraData) << 4,
                        load<uint32_t>(extra + kExtraHeaderA), load<uint32_t>(extra + kExtraHeaderB));
    }
    return result;
}

// Loads the language pack file; when it loaded (non-negative), the entry of
// group 46 matching the configured language is loaded as a tail call.
int32_t load_language_pack() {
    int32_t loaded;
    {
        GuestFrame frame(4);
        loaded = static_cast<int32_t>(call_game<uint32_t>(kAssetLoad, load<uint32_t>(kLangPackFile + kLangPackFileOffset),
                                                          load<uint32_t>(kLoadBufferWord)));
        if (loaded < 0) return loaded;
    }
    uint32_t entry;
    switch (load<uint8_t>(kLanguageByte)) {
        case 0: entry = 4; break;
        case 1: entry = 0; break;
        case 2: entry = 1; break;
        case 3: entry = 2; break;
        case 4: entry = 6; break;
        default: entry = 0; break;
    }
    return tail_call_game<int32_t>(kGroupLoadEntry, kLangPackGroup, entry);
}

// Loads the four asset files in order (the last two into the aligned block
// at offsets 768 and 22272), relocates the first file, and records the
// two file handles.
void load_game_assets() {
    GuestFrame frame(20);
    store<uint32_t>(kBaseWord, kBaseSource & kBaseAlignMask);
    call_game<uint32_t>(kAssetLoad, 1u, load<uint32_t>(kAssetFileA));
    call_game<uint32_t>(kAssetLoad, 2u, load<uint32_t>(kAssetFileB));
    call_game<uint32_t>(kAssetLoad, 3u, load<uint32_t>(kBaseWord) + kBlockBOffset);
    call_game<uint32_t>(kAssetLoad, 4u, load<uint32_t>(kBaseWord) + kBlockCOffset);
    call_game<void>(kRelocateBlock, load<uint32_t>(kAssetFileA));
    store<uint32_t>(kLoadedAssetsRecord + kLoadedFileA, load<uint32_t>(kAssetFileA));
    store<uint32_t>(kLoadedAssetsRecord + kLoadedFileB, load<uint32_t>(kAssetFileB));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D424, game_load_assets, game::engine::load_game_assets)
VS2_GAME_FUNCTION(0x0C0EC2D2, asset_release_slot, game::engine::release_slot)
VS2_GAME_FUNCTION(0x0C0EC5A4, asset_group_release_entry, game::engine::release_group_entry)
VS2_GAME_FUNCTION(0x0C0EC45C, asset_group_release_all, game::engine::release_group)
VS2_GAME_FUNCTION(0x0C0EC4C6, asset_group_load_entry, game::engine::load_group_entry)
VS2_GAME_FUNCTION(0x0C0ED594, asset_load_lang_pack, game::engine::load_language_pack)
