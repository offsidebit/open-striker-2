// Video-memory management of the Kamui graphics library (libninja kmi*): frame-buffer and texture allocation in the
// two texture banks, the banks' free memory, sorting their block lists, cache write-back and texture loading.
//
// Kamui keeps a pair of block lists per texture bank, 20-byte records at 0C18AE1C (bank 0) and 0C18AE30 (bank 1):
// the allocated blocks from +0 and the free blocks from +8 (each a head and a tail word), and the bank's size at +16.
// A block record has a flag halfword at +0, the next record at +8, its address at +12 and its size at +16.
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "texture_uploads.h"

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

namespace {

// A power-of-two side 8..1024 as the PVR's size code 0..7 (tex_size_to_code); -1 for any other.
int size_code(uint32_t side) {
    for (int code = 0; code < 8; ++code)
        if (side == (8u << code)) return code;
    return -1;
}

// A run of texels a load copies: `bytes` from guest address `texels` to texture memory at `vramOffset`.
struct LoadRun {
    uint32_t vramOffset, texels, bytes;
};

// Hands a loaded texture to the renderer, which decodes it now (render/texture_uploads.h): the polygon words that
// will name it are those tex_slot_compute_regs builds from the surface (format +8, width +12, height +16, flags +24,
// texture memory address +28), and its texels are the runs the load's DMA copies.
void hand_texture_to_renderer(uint32_t surface, std::initializer_list<LoadRun> runs) {
    constexpr uint32_t kFormat = 8, kWidth = 12, kHeight = 16, kFlags = 24, kAddress = 28;
    constexpr uint32_t kFlagMipmap = 1, kFlagTwiddled = 4, kFlagVq = 8, kFlagStride = 16;
    constexpr uint32_t kPixelFormatBits = 0x38000000;
    constexpr uint32_t kRamBase = 0x0C000000, kPhysicalMask = 0x1FFFFFFF;
    const int widthCode = size_code(load<uint32_t>(surface + kWidth));
    const int heightCode = size_code(load<uint32_t>(surface + kHeight));
    render::TexelRun hostRuns[2];
    int count = 0;
    for (const LoadRun& run : runs) {
        const uint32_t physical = run.texels & kPhysicalMask;
        if (count == 2 || physical < kRamBase || physical + run.bytes > kRamBase + kRamSize) count = -1;
        if (count < 0) break;
        hostRuns[count++] = {run.vramOffset, g_ram + (physical - kRamBase), run.bytes};
    }
    if (widthCode < 0 || heightCode < 0 || count <= 0) {
        // Not something the store can take: the renderer decodes it from texture memory.
        ++render::texture_upload_stats().rejected;
        return;
    }
    const uint32_t flags = load<uint32_t>(surface + kFlags), address = load<uint32_t>(surface + kAddress);
    uint32_t control = (flags & kFlagMipmap) << 31;
    control |= (flags & kFlagVq) << 27;
    control |= load<uint32_t>(surface + kFormat) & kPixelFormatBits;
    control |= (~flags & kFlagTwiddled) << 24;
    control |= (flags & kFlagStride) << 21;
    control |= address >> 3;
    render::texture_upload(control, static_cast<uint32_t>(widthCode << 3 | heightCode), hostRuns, count);
}

// The runs gfx_tex_load_dma_copy (0C04E0C0) copies for a small-VQ texture of `width` texels: the codebook part to
// `address`, the index part from where that ends to 2048 bytes further on. Its tables are indexed by
// tex_size_log2_code(width, width).
void hand_small_vq_to_renderer(uint32_t surface, uint32_t address, uint32_t texels, uint32_t width, uint32_t flags) {
    constexpr uint32_t kBytesPlain = 0x0C12B2B0, kBytesMipmapped = 0x0C12B2CC;
    constexpr uint32_t kIndexBytesPlain = 0x0C12B398, kIndexBytesMipmapped = 0x0C12B3C4;
    constexpr uint32_t kMipmapped = 1, kMipmapPadding = 10, kCodebookBytes = 2048, kUnknownSizeCode = 3;
    uint32_t code = kUnknownSizeCode;
    if (width >= 1 && width <= 1024 && (width & (width - 1)) == 0)
        for (code = 0; (1u << code) < width;) ++code;
    const bool mipmapped = (flags & kMipmapped) != 0;
    const uint32_t first = load<uint32_t>((mipmapped ? kBytesMipmapped : kBytesPlain) + 4 * code);
    const uint32_t second = load<uint32_t>((mipmapped ? kIndexBytesMipmapped : kIndexBytesPlain) + 4 * code) +
                            (mipmapped ? kMipmapPadding : 0);
    hand_texture_to_renderer(surface, {{address, texels, first}, {address + kCodebookBytes, texels + first, second}});
}

}  // namespace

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
        hand_small_vq_to_renderer(surface, target.video_address(), texels, target.width(), target.flags());
        return 0;
    }
    const uint32_t flags = target.flags();
    if ((flags & kFlagTwiddled) != 0 && (flags & kFlagMipmapped) != 0 && (flags & kFlagVq) == 0 &&
        (flags & kFlagPalettized) == 0) {
        call_game(kUploadMipmaps, target.video_address(), texels, target.width());
        // tex_upload_block: the levels go 4 bytes past the address, as many bytes as its table gives for the width
        // (a side of 8..1024 has code log2(side)), plus 4.
        constexpr uint32_t kMipmappedBytes = 0x0C12B340, kLevelsOffset = 4;
        const int code = size_code(target.width());
        if (code >= 0)
            hand_texture_to_renderer(surface, {{target.video_address() + kLevelsOffset, texels,
                                                load<uint32_t>(kMipmappedBytes + 4 * (code + 3)) + kLevelsOffset}});
        else
            hand_texture_to_renderer(surface, {});
    } else {
        call_game(kDmaCopy, target.video_address(), texels, target.bytes());
        hand_texture_to_renderer(surface, {{target.video_address(), texels, target.bytes()}});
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
