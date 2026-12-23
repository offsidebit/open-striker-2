// Texture descriptor helpers: sizing, allocation, release and the whole-table walks.
//
// A texture descriptor is a record whose first word carries the format kind in its low 16 bits (3 = the special
// compressed-block kind); +20 holds the data size, +24 the format flags and +28 the block handle.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "sdk/functions.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kKindMask = 0xFFFF;
constexpr uint32_t kBlockKind = 3;
constexpr uint32_t kDataSize = 20, kFormatFlags = 24, kBlockHandle = 28;

// Walks a table of 16-byte slot records (terminated by a record whose second word is -1) and ORs together the
// result of `visit` for every slot. The original keeps the index (+0), the combined result (+4) and the slot (+8) in
// the caller's frame; they are mirrored there.
template <typename Visit>
uint32_t visit_slot_table(const GuestFrame& frame, uint32_t table, Visit visit) {
    constexpr uint32_t kSlotBytes = 16, kTerminatorOffset = 4;
    constexpr int32_t kTerminator = -1;
    uint32_t combined = 0;
    uint32_t slot = table;
    uint32_t index = 0;
    store<uint32_t>(frame[4], combined);
    store<uint32_t>(frame[0], index);
    store<uint32_t>(frame[8], slot);
    while (load<int32_t>(slot + kTerminatorOffset) != kTerminator) {
        combined |= visit(index);
        store<uint32_t>(frame[4], combined);
        slot += kSlotBytes;
        store<uint32_t>(frame[8], slot);
        ++index;
        store<uint32_t>(frame[0], index);
    }
    return combined;
}

}  // namespace

// Binds every slot of the table to `second`; returns the OR of the per-slot results.
uint32_t gfx_tex_bind_all(uint32_t table, uint32_t second) {
    GuestFrame frame(24);  // pr and five local words: index, combined, slot, second, table
    store<uint32_t>(frame[16], table);
    store<uint32_t>(frame[12], second);
    return visit_slot_table(frame, table,
                            [&](uint32_t index) { return static_cast<uint32_t>(call::tex_slot_acquire_ref(table, second, index, 0u)); });
}

// Releases every slot of the table; returns the OR of the per-slot results.
uint32_t gfx_tex_release_all(uint32_t table, uint32_t second) {
    GuestFrame frame(24);  // pr and five local words: index, combined, slot, second, table
    store<uint32_t>(frame[16], table);
    store<uint32_t>(frame[12], second);
    return visit_slot_table(
        frame, table, [&](uint32_t index) {
            return static_cast<uint32_t>(call::gfx_tex_release_slot(table, second, index, 0u));
        });
}

// Queries every slot of the table; returns the OR of the per-slot attribute masks.
uint32_t gfx_tex_query_all(uint32_t table) {
    GuestFrame frame(20);  // pr and four local words: index, combined, slot, table
    store<uint32_t>(frame[12], table);
    return visit_slot_table(frame, table,
                            [&](uint32_t index) { return static_cast<uint32_t>(call::tex_reload_slot_attributes(table, index, 0u)); });
}

// Flushes the sort queues, then recomputes the registers of every texture slot (60-byte records starting at the
// pointer in 0C1BE578, count in 0C1BE57C) that has no data pointer at +40.
void tex_refresh_all() {
    constexpr uint32_t kSlotTablePointer = 0x0C1BE578, kSlotCount = 0x0C1BE57C;
    constexpr uint32_t kSlotBytes = 60, kDataPointer = 40;
    GuestFrame frame(16);  // saved r12..r14 and pr
    call::tex_flush_sort_queues();
    uint32_t slot = load<uint32_t>(kSlotTablePointer);
    for (int32_t index = 0; index < load<int32_t>(kSlotCount); ++index, slot += kSlotBytes) {
        if (load<uint32_t>(slot + kDataPointer) == 0) call::tex_slot_compute_regs(slot);
    }
}

// Computes the data size of a descriptor for its format (block kind, compressed, planar or twiddled), stores it
// at +20 and returns it.
uint32_t tex_compute_data_size(uint32_t descriptor) {
    constexpr uint32_t kFlagCompressed = 0x08, kFlagPlanar = 0x20;
    GuestFrame frame(8);  // saved r14 and pr
    uint32_t size;
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind) {
        size = call::gfx_tex_size_from_header(descriptor);
    } else {
        const uint32_t flags = load<uint32_t>(descriptor + kFormatFlags);
        if (flags & kFlagCompressed)
            size = call::tex_size_vq(descriptor);
        else if (flags & kFlagPlanar)
            size = call::tex_size_palettized(descriptor);
        else
            size = call::tex_size_twiddled(descriptor);
    }
    store<uint32_t>(descriptor + kDataSize, size);
    return size;
}

// Frees the memory behind a descriptor: the special kind through its own routine, the others by block handle.
// Returns 0, or 7 when it is not found.
int32_t tex_free_slot(uint32_t descriptor) {
    GuestFrame frame(8);  // saved r14 and pr
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind)
        return call::tex_bank_release_slot_block(descriptor);
    return call::tex_free_block(load<uint32_t>(descriptor + kBlockHandle));
}

// Builds the descriptor of a texture (`type`: storage kind in bits 8-15, pixel format in bits 0-7) and, when that
// yields nothing, allocates the texture block. A result of 3 (out of
// memory) additionally reports the failure through the error handler. Returns the allocation result.
uint32_t tex_alloc_by_format(uint32_t descriptor, uint32_t width, uint32_t height, uint32_t type) {
    constexpr uint32_t kOutOfMemory = 3;
    GuestFrame frame(12);  // saved r13, r14 and pr
    const int32_t unsupported = call::tex_compute_format_descriptor(descriptor, width, height, type);
    if (unsupported != 0) return static_cast<uint32_t>(unsupported);
    uint32_t result;
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind) {
        result = call::tex_fb_free_mem_query(descriptor);
    } else {
        result = static_cast<uint32_t>(call::kmiTXalloc(load<uint32_t>(descriptor + kDataSize), descriptor));
    }
    if (result == kOutOfMemory) call::tex_index_table_lookup(kOutOfMemory);
    return result;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02C308, gfx_tex_bind_all, game::gfx::gfx_tex_bind_all)
VS2_GAME_FUNCTION(0x0C02C756, gfx_tex_release_all, game::gfx::gfx_tex_release_all)
VS2_GAME_FUNCTION(0x0C02C474, gfx_tex_query_all, game::gfx::gfx_tex_query_all)
VS2_GAME_FUNCTION(0x0C025320, tex_refresh_all, game::gfx::tex_refresh_all)
VS2_GAME_FUNCTION(0x0C04DE26, tex_compute_data_size, game::gfx::tex_compute_data_size)
VS2_GAME_FUNCTION(0x0C04D908, tex_free_slot, game::gfx::tex_free_slot)
VS2_GAME_FUNCTION(0x0C04D28C, tex_alloc_by_format, game::gfx::tex_alloc_by_format)
