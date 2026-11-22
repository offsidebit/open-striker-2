// Video-memory management of the Kamui graphics library (libninja kmi*): frame-buffer and texture allocation in the
// two texture banks, the banks' free memory, sorting their block lists, cache write-back and texture loading.
//
// Kamui keeps a pair of block lists per texture bank, 20-byte records at 0C18AE1C (bank 0) and 0C18AE30 (bank 1):
// the allocated blocks from +0 and the free blocks from +8 (each a head and a tail word), and the bank's size at +16.
// A block record has a flag halfword at +0, the next record at +8, its address at +12 and its size at +16.
#include <initializer_list>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kBankLists = 0x0C18AE1C, kBankListsBytes = 20, kBanks = 2;
constexpr uint32_t kAllocatedList = 0, kFreeList = 8;   // head words of a bank's two lists

constexpr uint32_t kLibraryFlags = 0x0C23A660;
constexpr uint32_t kFlagTwoBanks = 0x04;                // allocations go to the bank with more room

class MemoryBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t flags() const { return load<uint16_t>(at(0)); }
    uint32_t next() const { return load<uint32_t>(at(8)); }
    int32_t size() const { return load<int32_t>(at(16)); }
};
constexpr uint16_t kBlockHeld = 0x04;   // an allocated block with this flag is not counted as reclaimable (meaning
                                        // of the flag not established)

// The surface descriptor (KMSURFACEDESC) the allocators and the texture loader work on.
class Surface : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t kind() const { return static_cast<uint16_t>(load<uint32_t>(at(0))); }   // 3: a small-VQ texture
    uint32_t width() const { return load<uint32_t>(at(12)); }
    uint32_t bytes() const { return load<uint32_t>(at(20)); }
    void set_bytes(uint32_t v) const { store<uint32_t>(at(20), v); }
    uint32_t flags() const { return load<uint32_t>(at(24)); }
    uint32_t video_address() const { return load<uint32_t>(at(28)); }
    void set_video_address(uint32_t v) const { store<uint32_t>(at(28), v); }
};

}  // namespace

// kmiFBalloc: video memory for a frame-buffer surface of `size` bytes, rounded up to 32. Frame buffers come in pairs
// sharing one block: a request takes a block of twice the size from a texture bank (bank 0; with two banks in use the
// larger bank, bank 0 on a tie) and remembers it (size at 0C18AE4C, block address at 0C18AE48); the next
// request of the same size gets the other half - the block's odd 32-bit words, at +4 in the 64-bit area - and
// forgets the pair. Stores the size and the address converted to the 32-bit area in the surface; returns 0, or the
// allocator's error.
int32_t kmi_fb_alloc(int32_t size, uint32_t surface) {
    constexpr int32_t kAlignment = 32;
    constexpr uint32_t kPairSize = 0x0C18AE4C, kPairBlock = 0x0C18AE48;
    constexpr uint32_t kOtherHalf = 4;
    constexpr uint32_t kBankSizeWord = 16;           // in each bank's list record
    constexpr uint32_t kAllocKindBlock = 0x0C055DF2;   // tex_bank_alloc_kind_block(bank, bytes, surface, kind)
    constexpr uint32_t kFrameBufferKind = 8;
    constexpr uint32_t kEncodeAddress = 0x0C0570DE;    // tex_encode_addr(64-bit area address) -> 32-bit area
    constexpr uint32_t kFrameBytes = 24;               // r10-r14 and pr
    GuestFrame frame(kFrameBytes);

    const int32_t remainder = size % kAlignment;       // C remainder: negative for a negative size
    uint32_t rounded = static_cast<uint32_t>(size);
    if (remainder != 0) rounded += static_cast<uint32_t>(kAlignment - remainder);
    const Surface target(surface);

    if (load<uint32_t>(kPairSize) == rounded) {
        target.set_bytes(rounded);
        target.set_video_address(call_game<uint32_t>(kEncodeAddress, load<uint32_t>(kPairBlock) + kOtherHalf));
        store<uint32_t>(kPairSize, 0);
        store<uint32_t>(kPairBlock, 0);
        return 0;
    }

    uint32_t bank = 0;
    if ((load<uint32_t>(kLibraryFlags) & kFlagTwoBanks) != 0) {
        const uint32_t first = load<uint32_t>(kBankLists + kBankSizeWord);
        const uint32_t second = load<uint32_t>(kBankLists + kBankListsBytes + kBankSizeWord);
        bank = first >= second ? 0 : 1;
    }
    const int32_t status = call_game<int32_t>(kAllocKindBlock, bank, rounded << 1, surface, kFrameBufferKind);
    if (status != 0) return status;
    store<uint32_t>(kPairSize, rounded);
    store<uint32_t>(kPairBlock, target.video_address());
    const uint32_t block = target.video_address();
    target.set_bytes(rounded);
    target.set_video_address(call_game<uint32_t>(kEncodeAddress, block));
    return 0;
}

// kmiTXalloc: `size` bytes of texture memory for `surface` (tex_bank_alloc_block). With two banks in use the bank
// with the larger free block gets it (bank 0 on a tie); otherwise bank 1. Returns the allocator's status.
int32_t kmi_tx_alloc(uint32_t size, uint32_t surface) {
    constexpr uint32_t kGetFreeMemory = 0x0C055726;    // kmiFBgetfreememEx(&largest0, &largest1)
    constexpr uint32_t kAllocBlock = 0x0C055FCA;       // tex_bank_alloc_block(bank, bytes, surface)
    constexpr uint32_t kFrameBytes = 20;               // r13, r14, pr and the two results
    constexpr uint32_t kLargestFirst = 0, kLargestSecond = 4;
    GuestFrame frame(kFrameBytes);
    uint32_t bank = 1;
    if ((load<uint32_t>(kLibraryFlags) & kFlagTwoBanks) != 0) {
        call_game(kGetFreeMemory, frame[kLargestFirst], frame[kLargestSecond]);
        bank = load<int32_t>(frame[kLargestFirst]) >= load<int32_t>(frame[kLargestSecond]) ? 0 : 1;
    }
    return call_game<int32_t>(kAllocBlock, bank, size, surface);
}

// kmiFBgetfreememEx: the size of the largest reclaimable block of each texture bank - any free block, or an
// allocated one without the held flag - stored at `largestFirst` (bank 0) and `largestSecond` (bank 1). Returns 0.
int32_t kmi_fb_get_free_mem_ex(uint32_t largestFirst, uint32_t largestSecond) {
    int32_t largest[kBanks] = {0, 0};
    for (uint32_t bank = 0; bank < kBanks; ++bank) {
        const uint32_t lists = kBankLists + kBankListsBytes * bank;
        for (MemoryBlock block(load<uint32_t>(lists + kFreeList)); block; block = MemoryBlock(block.next())) {
            if (block.size() > largest[bank]) largest[bank] = block.size();
        }
        for (MemoryBlock block(load<uint32_t>(lists + kAllocatedList)); block; block = MemoryBlock(block.next())) {
            if ((block.flags() & kBlockHeld) == 0 && block.size() > largest[bank]) largest[bank] = block.size();
        }
    }
    store<int32_t>(largestFirst, largest[0]);
    store<int32_t>(largestSecond, largest[1]);
    return 0;
}

// kmiFBSortQueue: sorts the four block lists by address (tex_block_list_sort(head, tail)): both banks' allocated
// lists, then both free lists. Returns 0.
int32_t kmi_fb_sort_queue() {
    constexpr uint32_t kSortList = 0x0C056740;
    constexpr uint32_t kTail = 4;                      // the tail word follows each head word
    constexpr uint32_t kFrameBytes = 12;               // r13, r14 and pr
    GuestFrame frame(kFrameBytes);
    for (const uint32_t list : {kAllocatedList, kFreeList}) {
        for (uint32_t bank = 0; bank < kBanks; ++bank) {
            const uint32_t head = kBankLists + kBankListsBytes * bank + list;
            call_game(kSortList, head, head + kTail);
        }
    }
    return 0;
}

// kmiPurgeMemory: writes the operand-cache lines covering `size` bytes from `address` back to memory (ocbwb), one
// 32-byte line at a time up to and including the line at `address + size`.
void kmi_purge_memory(uint32_t address, uint32_t size) {
    constexpr uint32_t kWriteBackLine = 0x0C058A4E;    // cache_writeback_line(address)
    constexpr uint32_t kLineBytes = 32;
    constexpr uint32_t kLoopHead = 0x0C058AE2;
    constexpr uint32_t kFrameBytes = 16;               // r12-r14 and pr
    GuestFrame frame(kFrameBytes);
    const uint32_t end = address + size;
    uint32_t line = address;
    if (line > end) return;
    for (;;) {
        call_game(kWriteBackLine, line);
        line += kLineBytes;
        if (line > end) break;
        loop_back_edge(kLoopHead);
    }
}

// kmiCopyFromFrameBuffer: copies `bytes` of texture memory at offset `source` (the uncached 64-bit area) to main
// memory at `destination` (sq_copy_words) and writes the destination's cache lines back. Returns 1.
int32_t kmi_copy_from_frame_buffer(uint32_t destination, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kTextureMemory64 = 0xA4000000;
    constexpr uint32_t kCopyWords = 0x0C058A3E;        // sq_copy_words(destination, source, bytes)
    constexpr uint32_t kPurgeMemory = 0x0C058ACE;      // kmiPurgeMemory(address, bytes)
    constexpr uint32_t kFrameBytes = 16;               // pr and the three spilled arguments
    GuestFrame frame(kFrameBytes);
    call_game(kCopyWords, destination, source + kTextureMemory64, bytes);
    call_game(kPurgeMemory, destination, bytes);
    return 1;
}

// kmLoadTexture: loads the texels at `texels` into the video memory of `surface`. Either option set to 1 is refused
// with status 4 (the meaning of the two options is not established). Small-VQ textures go through 0C04E0C0;
// twiddled mipmapped textures that are neither VQ nor palettized through tex_upload_block, which sends the mip levels;
// everything else is one DMA copy of the surface's size (ta_dma_copy_block). Returns 0.
int32_t km_load_texture(uint32_t surface, uint32_t texels, uint32_t optionA, uint32_t optionB) {
    constexpr uint32_t kRefused = 4;
    constexpr uint16_t kSmallVq = 3;
    constexpr uint32_t kFlagMipmapped = 0x01, kFlagTwiddled = 0x04, kFlagVq = 0x08, kFlagPalettized = 0x20;
    constexpr uint32_t kLoadSmallVq = 0x0C04E0C0;      // (address, texels, width, flags)
    constexpr uint32_t kUploadMipmaps = 0x0C04E040;    // tex_upload_block(address, texels, width)
    constexpr uint32_t kDmaCopy = 0x0C058B60;          // ta_dma_copy_block(address, texels, bytes)
    constexpr uint32_t kFrameBytes = 8;                // r14 and pr
    GuestFrame frame(kFrameBytes);
    if (optionA == 1 || optionB == 1) return kRefused;
    const Surface target(surface);
    if (target.kind() == kSmallVq) {
        call_game(kLoadSmallVq, target.video_address(), texels, target.width(), target.flags());
        return 0;
    }
    const uint32_t flags = target.flags();
    if ((flags & kFlagTwiddled) != 0 && (flags & kFlagMipmapped) != 0 && (flags & kFlagVq) == 0 &&
        (flags & kFlagPalettized) == 0) {
        call_game(kUploadMipmaps, target.video_address(), texels, target.width());
    } else {
        call_game(kDmaCopy, target.video_address(), texels, target.bytes());
    }
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C054DC0, kmiFBalloc, game::sdk::kmi_fb_alloc)
VS2_GAME_FUNCTION(0x0C054FE0, kmiTXalloc, game::sdk::kmi_tx_alloc)
VS2_GAME_FUNCTION(0x0C055726, kmiFBgetfreememEx, game::sdk::kmi_fb_get_free_mem_ex)
VS2_GAME_FUNCTION(0x0C0557AE, kmiFBSortQueue, game::sdk::kmi_fb_sort_queue)
VS2_GAME_FUNCTION(0x0C058ACE, kmiPurgeMemory, game::sdk::kmi_purge_memory)
VS2_GAME_FUNCTION(0x0C058C42, kmiCopyFromFrameBuffer, game::sdk::kmi_copy_from_frame_buffer)
VS2_GAME_FUNCTION(0x0C04D4DA, kmLoadTexture, game::sdk::km_load_texture)
