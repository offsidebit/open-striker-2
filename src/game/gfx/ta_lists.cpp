// The tile accelerator's per-frame list addresses: five object-list pointers (one per polygon list) chosen from the
// frame slot's block and advanced by the space already used, and the uncached copy into video memory.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kListCount = 5;

}  // namespace

// Makes frame slot `slot`'s list block the active one: the active-block pointer (0C20F394) is set to the slot's
// 5-word block (always block 0 in single-buffer mode), the block is copied word by word into the list addresses
// (through the pointer at 0C20F398, re-read for every word as in the original) and saved at 0C20F3E4, the slot's
// parity is recorded, and every list address is advanced by the list's used size in words (0C20F404).
void ta_select_list_block(uint32_t slot) {
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0;      // 1: only block 0 exists
    constexpr uint32_t kSlotBlocks = 0x0C20F3A8;        // 5-word blocks, one per frame slot
    constexpr uint32_t kBlockBytes = 4 * kListCount;
    constexpr uint32_t kActiveBlock = 0x0C20F394;       // pointer to the selected block
    constexpr uint32_t kListAddresses = 0x0C20F398;     // pointer to the live list addresses
    constexpr uint32_t kSavedAddresses = 0x0C20F3E4;    // copy of the addresses before they are advanced
    constexpr uint32_t kSlotParity = 0x0C20F390;
    constexpr uint32_t kUsedWords = 0x0C20F404;         // words already used in each list

    bus::store<uint32_t>(kActiveBlock, bus::load<uint32_t>(kSingleBuffer) == 1 ? kSlotBlocks : slot * kBlockBytes + kSlotBlocks);
    for (uint32_t i = 0; i < kListCount; ++i) {
        const uint32_t value = bus::load<uint32_t>(bus::load<uint32_t>(kActiveBlock) + 4 * i);
        bus::store<uint32_t>(bus::load<uint32_t>(kListAddresses) + 4 * i, value);
    }
    for (uint32_t i = 0; i < kListCount; ++i) {
        bus::store<uint32_t>(kSavedAddresses + 4 * i, bus::load<uint32_t>(bus::load<uint32_t>(kListAddresses) + 4 * i));
    }
    bus::store<uint32_t>(kSlotParity, slot & 1);
    for (uint32_t i = 0; i < kListCount; ++i) {
        const uint32_t usedBytes = bus::load<uint32_t>(kUsedWords + 4 * i) << 2;
        const uint32_t list = bus::load<uint32_t>(kListAddresses) + 4 * i;
        bus::store<uint32_t>(list, bus::load<uint32_t>(list) + usedBytes);
    }
}

// Copies `bytes` (a multiple of 4) from `source` to video memory at `offset`, through its uncached mirror
// (0xA5000000), with the store-queue word copier. Returns 1.
int32_t ta_write_fifo_word(uint32_t offset, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kVideoMemoryUncached = 0xA5000000;
    call::sq_copy_words(offset + kVideoMemoryUncached, source, bytes);
    return 1;
}

void write_video_words(uint32_t offset, const uint32_t* words, uint32_t count) {
    constexpr uint32_t kVideoMemoryUncached = 0xA5000000;
    for (uint32_t i = 0; i < count; ++i) bus::store<uint32_t>(kVideoMemoryUncached + offset + 4 * i, words[i]);
}

// Writes the 6-word dummy object (a 0x10000000 header and five 0x80000000 words) to video
// memory at `offset`.
void ta_write_dummy_object(uint32_t offset) {
    constexpr uint32_t kHeader = 0x10000000, kFiller = 0x80000000;
    constexpr uint32_t kObject[] = {kHeader, kFiller, kFiller, kFiller, kFiller, kFiller};
    write_video_words(offset, kObject, 6);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C050080, ta_select_list_block, game::gfx::ta_select_list_block)
VS2_GAME_FUNCTION(0x0C058AFC, ta_write_fifo_word, game::gfx::ta_write_fifo_word)
VS2_GAME_FUNCTION(0x0C058EE8, ta_write_dummy_object, game::gfx::ta_write_dummy_object)
