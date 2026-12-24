// Texture attributes and texture release for the chain of 80-byte parts of a model.
//
// A model starts with a status word (negative: not loaded) and, from +24, its parts: each part has its texture
// reference at +32 (negative: none), its attribute word at +12 (bits 21-26 are kept by the caller's settings, bits
// 27-29 the texture kind), the entry of its block table at +60, and at +76 the distance to the word that says
// whether another part follows (the next part itself starts 80 bytes after it).
//
// The originals hold their cursors and constants in r8..r14 across their calls, and some callees read those
// registers (tex_free_slot reads r11), so the rewrites keep them there the same way and restore them on return.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPartsOffset = 24, kPartBytes = 80;
constexpr uint32_t kPartTexture = 32, kPartAttributes = 12, kPartBlockEntry = 60, kPartNextOffset = 76;
constexpr uint32_t kKeptAttributeBits = 0x07E00000;

constexpr uint32_t kTextureIndexBase = 0x0C1BED3C;    // added to every texture reference
constexpr uint32_t kTextureSlotTable = 0x0C1ABFDC;    // pointer to 8-byte {use count, slot} entries
constexpr uint32_t kTextureSlotRecords = 0x0C1BE578;  // pointer to 60-byte slot records
constexpr uint32_t kSlotRecordBytes = 60, kSlotRecordBlock = 40, kSlotRecordLoaded = 44, kSlotRecordIndex = 56;
constexpr uint32_t kBlocksLocked = 0x0C18A60C;        // nonzero: texture blocks are not released
constexpr uint32_t kBlockReleaseEnabled = 0x0C1BEFC0;

bool model_has_parts(uint32_t model) {
    return static_cast<int32_t>(load<uint32_t>(model)) >= 0 && load<uint32_t>(model + kPartsOffset) != 0;
}

}  // namespace

// tex_apply_default_attr_slot (model, remap, useRemap): gives every part of a loaded model its texture slot's
// attributes, or the defaults when it has no texture, keeping its attribute bits 21-26. With `remap` and
// `useRemap` set, a part's texture reference indexes the 16-byte remap records (+12: the reference to use).
// Returns 1 when some referenced slot was empty (its part then gets the defaults), else 0.
uint32_t apply_part_texture_attributes(uint32_t model, uint32_t remap, uint32_t useRemap) {
    if (!model_has_parts(model)) return 0;
    uint32_t missing = 0;
    const bool remapped = useRemap != 0 && remap != 0;
    uint32_t next = model + kPartsOffset;
    for (;;) {
        const uint32_t part = next;
        int32_t slot = static_cast<int32_t>(load<uint32_t>(part + kPartTexture));
        next += kPartBytes;
        if (slot >= 0) {
            if (remapped)
                slot = static_cast<int32_t>(load<uint32_t>(static_cast<uint32_t>(slot) * 16 + remap + 12));
            const uint32_t base = load<uint32_t>(kTextureIndexBase);
            const uint32_t table = load<uint32_t>(kTextureSlotTable);
            const uint32_t entry = (static_cast<uint32_t>(slot) + base) * 8 + table;
            if (load<uint32_t>(entry) == 0) {
                missing = 1;
                slot = -1;
            } else {
                slot = static_cast<int32_t>(load<uint32_t>(entry + 4));
            }
        }
        const uint32_t kept = load<uint32_t>(part + kPartAttributes) & kKeptAttributeBits;
        if (slot >= 0)
            call::tex_get_slot_attr(part, static_cast<uint32_t>(slot));
        else
            call::tex_apply_default_attr(part);
        store<uint32_t>(part + kPartAttributes, load<uint32_t>(part + kPartAttributes) | kept);
        next += load<uint32_t>(part + kPartNextOffset);
        if (load<uint32_t>(next) == 0) break;
        loop_back_edge(0x0C03B5A2);
    }
    return missing;
}

// tex_free_slot_index_range (model, remap, useRemap): releases the textures of a loaded model's parts. For each
// part with a texture (remapped as above) whose slot is in use, the use count drops; at zero the slot record's
// block is freed unless it is still loaded (result 1 when tex_free_slot freed one), the record is marked free
// (+44 = 0, +56 = -1), the texture index is released and the slot entry cleared to -1. Independently, unless block
// release is locked, parts of texture kind 5 or 6 release their table entry's blocks. Returns 1 when a slot block
// was freed, else 0.
uint32_t release_part_textures(uint32_t model, uint32_t remap, uint32_t useRemap) {
    if (!model_has_parts(model)) return 0;
    const bool remapped = useRemap != 0 && remap != 0;
    uint32_t freed = 0;
    uint32_t next = model + kPartsOffset;
    for (;;) {
        const uint32_t part = next;
        uint32_t reference = load<uint32_t>(part + kPartTexture);
        next += kPartBytes;
        if (static_cast<int32_t>(reference) >= 0) {
            if (remapped)
                reference = load<uint32_t>(reference * 16 + remap + 12);
            const uint32_t table = load<uint32_t>(kTextureSlotTable);
            const uint32_t entryOffset = (reference + load<uint32_t>(kTextureIndexBase)) * 8;
            if (load<uint32_t>(table + entryOffset) > 0) {
                const uint32_t count = load<uint32_t>(load<uint32_t>(kTextureSlotTable) + entryOffset) - 1;
                store<uint32_t>(load<uint32_t>(kTextureSlotTable) + entryOffset, count);
                if (load<uint32_t>(load<uint32_t>(kTextureSlotTable) + entryOffset) == 0) {
                    const uint32_t slot = load<uint32_t>(load<uint32_t>(kTextureSlotTable) + entryOffset + 4);
                    const uint32_t recordOffset = multiply_32(kSlotRecordBytes, slot);
                    if (load<uint32_t>(load<uint32_t>(kTextureSlotRecords) + recordOffset + kSlotRecordBlock) == 0) {
                        if (call::tex_free_slot(load<uint32_t>(kTextureSlotRecords) + recordOffset) != 0)
                            freed = 1;
                    }
                    store<uint32_t>(load<uint32_t>(kTextureSlotRecords) + recordOffset + kSlotRecordLoaded, 0);
                    store<uint32_t>(load<uint32_t>(kTextureSlotRecords) + recordOffset + kSlotRecordIndex,
                                    0xFFFFFFFFu);
                    call::tex_free_index(slot);
                    store<uint32_t>(load<uint32_t>(kTextureSlotTable) + entryOffset + 4, 0xFFFFFFFFu);
                }
            }
        }
        if (load<uint32_t>(kBlocksLocked) == 0) {
            const uint32_t kind = (load<uint32_t>(part + kPartAttributes) >> 27) & 7;
            if (load<uint32_t>(kBlockReleaseEnabled) != 0 && (kind == 5 || kind == 6))
                call::tex_free_entry_blocks(load<uint32_t>(part + kPartBlockEntry));
        }
        next += load<uint32_t>(part + kPartNextOffset);
        if (load<uint32_t>(next) == 0) break;
        loop_back_edge(0x0C03B6B4);
    }
    return freed;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03B560, tex_apply_default_attr_slot, game::gfx::apply_part_texture_attributes)
VS2_GAME_FUNCTION(0x0C03B650, tex_free_slot_index_range, game::gfx::release_part_textures)
