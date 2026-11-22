// Set-up of the SDK's memory heap (the allocator whose free() is at 0C0496F4).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// Makes [base, base + size) the heap, both aligned to 32 bytes (base rounded up, size down): records base, cursor
// and size, empties the free list (its anchor at 0C20F260 links to itself), turns the whole area into one block
// (32-byte header, its length in 32-byte units at +4) and hands that block to free(), whose result it returns.
uint32_t heap_init(uint32_t base, uint32_t size) {
    constexpr uint32_t kHeapBase = 0x0C20F284, kHeapSize = 0x0C20F288, kHeapCursor = 0x0C20F28C;
    constexpr uint32_t kFreeList = 0x0C20F280;      // word: the free list's anchor block
    constexpr uint32_t kFreeAnchor = 0x0C20F260;    // anchor block: next (+0), length (+4)
    constexpr uint32_t kFree = 0x0C0496F4;          // free(block data)
    constexpr uint32_t kAlignMask = 31, kHeaderBytes = 32, kUnitShift = 5;
    const uint32_t alignedBase = (base + kAlignMask) & ~kAlignMask;
    const uint32_t alignedSize = size & ~kAlignMask;
    store<uint32_t>(kHeapBase, alignedBase);
    store<uint32_t>(kHeapCursor, alignedBase);
    store<uint32_t>(kHeapSize, alignedSize);
    store<uint32_t>(kFreeList, kFreeAnchor);
    store<uint32_t>(kFreeAnchor, kFreeAnchor);
    store<uint32_t>(kFreeAnchor + 4, 0);
    const uint32_t block = load<uint32_t>(kHeapBase);
    store<uint32_t>(block + 4, alignedSize >> kUnitShift);
    return tail_call_game<uint32_t>(kFree, block + kHeaderBytes);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C049594, sdk_heap_init, game::engine::heap_init)
