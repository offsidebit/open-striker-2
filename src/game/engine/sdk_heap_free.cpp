// free() of the SDK's memory heap (set up by sdk_heap_init): a first-fit free list in address order, kept circular
// through an anchor block, with 32-byte block headers {next free block, length in 32-byte units}.
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kFreeList = 0x0C20F280;   // word: the block the next search starts from
constexpr uint32_t kHeaderBytes = 32;
constexpr uint32_t kUnitShift = 5;
constexpr uint32_t kNext = 0, kUnits = 4;

uint32_t block_end(uint32_t block) { return block + (load<uint32_t>(block + kUnits) << kUnitShift); }

}  // namespace

// free(data): with interrupts masked, links the block whose data starts at `data` back into the free list after
// the free block `p` that precedes it (or, at the wrap-around point, after the highest one), merging it with its
// neighbours when they touch. A null pointer only masks and unmasks. Returns the status register it restores (the
// original leaves it in r0).
uint32_t heap_free(uint32_t data) {
    const uint32_t savedMask = interrupt_mask();
    set_interrupt_mask(15);
    if (data == 0) {
        g_cpu.t = 1;  // the original's last test (tst r4,r4) is part of the status register it restores
        return set_interrupt_mask(savedMask);
    }
    const uint32_t block = data - kHeaderBytes;
    uint32_t p = load<uint32_t>(kFreeList);
    for (;;) {
        // The loop is entered at its test: stop at the free block right below `block`...
        if (block > p && block < load<uint32_t>(p + kNext)) break;
        loop_back_edge(0x0C049716);
        // ... or at the highest free block, when `block` lies above it or below the lowest.
        const uint32_t next = load<uint32_t>(p + kNext);
        if (p >= next && (block > p || block < next)) break;
        p = load<uint32_t>(p + kNext);
    }
    if (block_end(block) == load<uint32_t>(p + kNext)) {
        const uint32_t upper = load<uint32_t>(p + kNext);
        store<uint32_t>(block + kUnits, load<uint32_t>(block + kUnits) + load<uint32_t>(upper + kUnits));
        store<uint32_t>(block + kNext, load<uint32_t>(load<uint32_t>(p + kNext) + kNext));
    } else {
        store<uint32_t>(block + kNext, load<uint32_t>(p + kNext));
    }
    const bool mergesBelow = block_end(p) == block;
    if (mergesBelow) {
        store<uint32_t>(p + kUnits, load<uint32_t>(p + kUnits) + load<uint32_t>(block + kUnits));
        store<uint32_t>(p + kNext, load<uint32_t>(block + kNext));
    } else {
        store<uint32_t>(p + kNext, block);
    }
    store<uint32_t>(kFreeList, p);
    g_cpu.t = mergesBelow;  // the original's last comparison, part of the status register it restores
    return set_interrupt_mask(savedMask);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0496F4, free, game::engine::heap_free)
