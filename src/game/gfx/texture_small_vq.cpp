// Small-VQ textures: their size in video memory and their upload. A small-VQ texture is a codebook followed by the
// index data; the four tables at 0C12B2B0 / 0C12B2CC (codebook-and-index bytes without and with mipmaps) and
// 0C12B398 / 0C12B3C4 (the index part alone) are indexed by the size code of the width (tex_size_log2_code).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBytesPlain = 0x0C12B2B0, kBytesMipmapped = 0x0C12B2CC;
constexpr uint32_t kIndexBytesPlain = 0x0C12B398, kIndexBytesMipmapped = 0x0C12B3C4;
constexpr uint32_t kMipmapped = 0x1;
constexpr uint32_t kMipmapPadding = 10;            // bytes added for mipmapped textures
constexpr uint32_t kCodebookBytes = 2048;

constexpr uint32_t kSizeCode = 0x0C04DD80;         // tex_size_log2_code(width, height)
constexpr uint32_t kDmaCopyBlock = 0x0C058B60;     // ta_dma_copy_block(destination, source, bytes)

uint32_t table_word(uint32_t table, uint32_t code) { return load<uint32_t>(table + 4 * code); }

}  // namespace

// gfx_tex_size_from_header: the bytes of the texture whose header is at `header` (+12 width, +16 height, +24 flags
// with bit 0: mipmapped). Without mipmaps: a quarter of the texels (one index byte per 2x2 block) plus the plain
// table's bytes. With mipmaps the halved levels are added down to a side of 1 (2 bytes for the 1x1 level, else
// its block count), then 10 and the mipmapped table's bytes. MACL is left holding the last product.
uint32_t gfx_tex_size_from_header(uint32_t header) {
    const uint32_t width = load<uint32_t>(header + 12), height = load<uint32_t>(header + 16);
    uint32_t blocksWide = width >> 1, blocksHigh = height >> 1;
    uint32_t bytes = multiply_32(blocksHigh, blocksWide);
    uint32_t code;
    {
        GuestFrame frame(28);   // four saved registers, pr, the height and the width
        store<uint32_t>(frame[4], width);
        store<uint32_t>(frame[0], height);
        code = call_game<uint32_t>(kSizeCode, width, height);
    }
    if ((load<uint32_t>(header + 24) & kMipmapped) == 0) return bytes + table_word(kBytesPlain, code);

    blocksWide >>= 1;
    blocksHigh >>= 1;
    uint32_t side = blocksWide >= blocksHigh ? blocksHigh : blocksWide;
    if (side > 1) {
        for (;;) {
            const uint32_t level = multiply_32(blocksHigh, blocksWide);
            blocksWide >>= 1;
            blocksHigh >>= 1;
            side >>= 1;
            bytes += level;
            if (side <= 1) break;
            loop_back_edge(0x0C04E000);
        }
    }
    if (blocksWide == blocksHigh)
        bytes += 2;
    else
        bytes += multiply_32(blocksHigh, blocksWide);
    bytes += kMipmapPadding;
    return bytes + table_word(kBytesMipmapped, code);
}

// gfx_tex_load_dma_copy: uploads a small-VQ texture of `width` texels from `source` to `destination` (the codebook
// part first, then the index part 2048 bytes further on, by tail call). `flags` bit 0: mipmapped.
uint32_t gfx_tex_load_dma_copy(uint32_t destination, uint32_t source, uint32_t width, uint32_t flags) {
    uint32_t firstBytes, secondBytes;
    {
        GuestFrame frame(28);   // four saved registers, pr, the width and the flags
        store<uint32_t>(frame[0], width);
        store<uint32_t>(frame[4], flags);
        const uint32_t code = call_game<uint32_t>(kSizeCode, width, width);
        if (load<uint32_t>(frame[4]) & kMipmapped) {
            firstBytes = table_word(kBytesMipmapped, code);
            secondBytes = table_word(kIndexBytesMipmapped, code) + kMipmapPadding;
        } else {
            firstBytes = table_word(kBytesPlain, code);
            secondBytes = table_word(kIndexBytesPlain, code);
        }
        call_game(kDmaCopyBlock, destination, source, firstBytes);
    }
    return tail_call_game<uint32_t>(kDmaCopyBlock, destination + kCodebookBytes, source + firstBytes, secondBytes);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04DFBC, gfx_tex_size_from_header, game::gfx::gfx_tex_size_from_header)
VS2_GAME_FUNCTION(0x0C04E0C0, gfx_tex_load_dma_copy, game::gfx::gfx_tex_load_dma_copy)
