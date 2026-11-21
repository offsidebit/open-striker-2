// Laying out the tile accelerator's five polygon-list areas (opaque, opaque modifier, translucent, translucent
// modifier, punch-through) in each frame slot's list memory. The 5-word blocks at 0C20F3A8, one per frame slot,
// receive the lists' start addresses (ta_select_list_block in ta_lists.cpp later copies the active one).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// `opaque` .. `translucentModifier` and the fifth argument (on the stack, punch-through) are the lists' sizes in
// words; the seventh argument (the sixth is not used) is the number of frame slots: 2, or 1 in single-buffer mode.
// The sizes are recorded in bytes at 0C23AB20. Slot 0's lists start at the list memory address (0C23AA9C) rounded
// up to 32 bytes; each list takes its size plus 23 words, rounded down to a multiple of 8 words, and a list of size
// 0 gets a null address. In single-buffer mode the list whose number (32 + list) is in 0C23AA7C is not laid out but
// pointed at the tile accelerator's input FIFO. Slot 1 starts where slot 0's lists end. Returns 0.
//
// The two slot base addresses are locals of the original's frame; it has room for two slots only, which is all its
// callers ask for.
int32_t ta_layout_list_blocks(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent,
                              uint32_t translucentModifier) {
    constexpr uint32_t kListCount = 5, kMaxSlots = 2;
    constexpr uint32_t kListBytes = 0x0C23AB20;       // five u32: the lists' sizes in bytes
    constexpr uint32_t kListMemory = 0x0C23AA9C;      // u32: where slot 0's lists may start
    constexpr uint32_t kSlotBlocks = 0x0C20F3A8;      // 5-word blocks, one per frame slot
    constexpr uint32_t kBlockBytes = 4 * kListCount;
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0;    // 1: single-buffer mode
    constexpr uint32_t kDirectList = 0x0C23AA7C;      // in that mode: 32 + the list sent straight to the FIFO
    constexpr uint32_t kFirstListNumber = 32;
    constexpr uint32_t kTaFifo = 0x10000000;
    constexpr uint32_t kAlignMask = 31;               // slot bases are 32-byte aligned
    constexpr uint32_t kListPadding = 23, kListAlignWords = 8;

    const uint32_t punchThrough = stack_argument<uint32_t>(0);
    const uint32_t slots = stack_argument<uint32_t>(2);
    const uint32_t sizes[kListCount] = {opaque, opaqueModifier, translucent, translucentModifier, punchThrough};

    for (uint32_t list = 0; list < kListCount; ++list) store<uint32_t>(kListBytes + 4 * list, sizes[list] << 2);

    uint32_t bases[kMaxSlots] = {load<uint32_t>(kListMemory), 0};
    for (uint32_t slot = 0; slot < slots && slot < kMaxSlots; ++slot) {
        if ((bases[slot] & kAlignMask) != 0) bases[slot] = (bases[slot] + kAlignMask) & ~kAlignMask;
        const uint32_t block = kSlotBlocks + kBlockBytes * slot;
        uint32_t usedWords = 0;
        for (uint32_t list = 0; list < kListCount; ++list) {
            const uint32_t entry = block + 4 * list;
            if (load<uint32_t>(kSingleBuffer) == 1 && load<uint32_t>(kDirectList) == kFirstListNumber + list) {
                store<uint32_t>(entry, kTaFifo);
            } else if (sizes[list] != 0) {
                store<uint32_t>(entry, bases[slot] + 4 * usedWords);
                usedWords = (usedWords + sizes[list] + kListPadding) & ~(kListAlignWords - 1);
            } else {
                store<uint32_t>(entry, 0);
            }
        }
        // The next slot starts after this one's lists, counted from slot 0's base.
        bases[1] = bases[0] + 4 * usedWords;
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C051058, ta_layout_list_blocks, game::gfx::ta_layout_list_blocks)
