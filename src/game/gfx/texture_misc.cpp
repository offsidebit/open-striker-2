// Texture descriptor helpers: sizing, allocation, release and the whole-table walks.
//
// A texture descriptor is a record whose first word carries the format kind in its low 16 bits (3 = the special
// compressed-block kind); +20 holds the data size, +24 the format flags and +28 the block handle.
#include "abi.h"
#include "guest.h"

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
    constexpr uint32_t kBindSlot = 0x0C02BFCC;
    GuestFrame frame(24);  // pr and five local words: index, combined, slot, second, table
    store<uint32_t>(frame[16], table);
    store<uint32_t>(frame[12], second);
    return visit_slot_table(frame, table,
                            [&](uint32_t index) { return call_game<uint32_t>(kBindSlot, table, second, index, 0u); });
}

// Releases every slot of the table; returns the OR of the per-slot results.
uint32_t gfx_tex_release_all(uint32_t table, uint32_t second) {
    constexpr uint32_t kReleaseSlot = 0x0C02C550;
    GuestFrame frame(24);  // pr and five local words: index, combined, slot, second, table
    store<uint32_t>(frame[16], table);
    store<uint32_t>(frame[12], second);
    return visit_slot_table(
        frame, table, [&](uint32_t index) { return call_game<uint32_t>(kReleaseSlot, table, second, index, 0u); });
}

// Queries every slot of the table; returns the OR of the per-slot attribute masks.
uint32_t gfx_tex_query_all(uint32_t table) {
    constexpr uint32_t kQuerySlot = 0x0C02C3A8;
    GuestFrame frame(20);  // pr and four local words: index, combined, slot, table
    store<uint32_t>(frame[12], table);
    return visit_slot_table(frame, table,
                            [&](uint32_t index) { return call_game<uint32_t>(kQuerySlot, table, index, 0u); });
}

// Flushes the sort queues, then recomputes the registers of every texture slot (60-byte records starting at the
// pointer in 0C1BE578, count in 0C1BE57C) that has no data pointer at +40.
void tex_refresh_all() {
    constexpr uint32_t kSlotTablePointer = 0x0C1BE578, kSlotCount = 0x0C1BE57C;
    constexpr uint32_t kSlotBytes = 60, kDataPointer = 40;
    constexpr uint32_t kFlushSortQueues = 0x0C04DA94, kComputeRegisters = 0x0C025470;
    GuestFrame frame(16);  // saved r12..r14 and pr
    call_game(kFlushSortQueues);
    uint32_t slot = load<uint32_t>(kSlotTablePointer);
    for (int32_t index = 0; index < load<int32_t>(kSlotCount); ++index, slot += kSlotBytes) {
        if (load<uint32_t>(slot + kDataPointer) == 0) call_game(kComputeRegisters, slot);
    }
}

// Computes the data size of a descriptor for its format (block kind, compressed, planar or twiddled), stores it
// at +20 and returns it.
uint32_t tex_compute_data_size(uint32_t descriptor) {
    constexpr uint32_t kFlagCompressed = 0x08, kFlagPlanar = 0x20;
    constexpr uint32_t kSizeBlock = 0x0C04DFBC, kSizeCompressed = 0x0C04DED4, kSizePlanar = 0x0C04DF32;
    constexpr uint32_t kSizeTwiddled = 0x0C04DE80;
    GuestFrame frame(8);  // saved r14 and pr
    uint32_t size;
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind) {
        size = call_game<uint32_t>(kSizeBlock, descriptor);
    } else {
        const uint32_t flags = load<uint32_t>(descriptor + kFormatFlags);
        if (flags & kFlagCompressed)
            size = call_game<uint32_t>(kSizeCompressed, descriptor);
        else if (flags & kFlagPlanar)
            size = call_game<uint32_t>(kSizePlanar, descriptor);
        else
            size = call_game<uint32_t>(kSizeTwiddled, descriptor);
    }
    store<uint32_t>(descriptor + kDataSize, size);
    return size;
}

// Frees the memory behind a descriptor: the special kind through its own routine, the others by block handle.
void tex_free_slot(uint32_t descriptor) {
    constexpr uint32_t kFreeBlockKind = 0x0C0553F0, kFreeBlock = 0x0C0552FA;
    GuestFrame frame(8);  // saved r14 and pr
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind)
        call_game(kFreeBlockKind, descriptor);
    else
        call_game(kFreeBlock, load<uint32_t>(descriptor + kBlockHandle));
}

// Builds the format descriptor and, when that yields nothing, allocates the texture block. A result of 3 (out of
// memory) additionally reports the failure through the error handler. Returns the allocation result.
uint32_t tex_alloc_by_format(uint32_t descriptor) {
    constexpr uint32_t kComputeFormat = 0x0C04DAA8, kAllocBlockKind = 0x0C0551B2, kAllocTexture = 0x0C054FE0;
    constexpr uint32_t kReportError = 0x0C0589D2, kOutOfMemory = 3;
    GuestFrame frame(12);  // saved r13, r14 and pr
    const uint32_t format = call_game<uint32_t>(kComputeFormat, descriptor);
    if (format != 0) return format;
    uint32_t result;
    if ((load<uint32_t>(descriptor) & kKindMask) == kBlockKind) {
        result = call_game<uint32_t>(kAllocBlockKind, descriptor);
    } else {
        result = call_game<uint32_t>(kAllocTexture, load<uint32_t>(descriptor + kDataSize), descriptor);
    }
    if (result == kOutOfMemory) call_game(kReportError, kOutOfMemory);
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
