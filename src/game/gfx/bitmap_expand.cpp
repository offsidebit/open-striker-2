// 1-bit bitmaps (the text/logo bitmaps at 0C19A4C8) expanded to one byte per pixel, and the horizontal mirror of
// such an expanded image.
#include "abi.h"
#include "gfx/functions.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::gfx {

// Expands 192 rows of one byte (8 pixels) from the bitmap at 0C19A4C8 + `offset` into 8-byte rows at
// `destination`, upside down and mirrored: row r goes to row 191 - r, pixel i (mask table 0C19ED89) to byte 7 - i.
// Set pixels become 15, clear ones 0.
void expand_bitmap(uint32_t offset, VmuPicture& picture) {
    constexpr uint32_t kBitmaps = 0x0C19A4C8;
    constexpr uint32_t kPixelMasks = 0x0C19ED89;   // one mask byte per pixel of a row
    constexpr int32_t kRows = 192;
    constexpr uint32_t kRowPixels = 8;
    constexpr uint8_t kSet = 15, kClear = 0;
    const uint32_t source = kBitmaps + offset;
    for (int32_t row = 0; row < kRows; ++row) {
        uint32_t out = static_cast<uint32_t>(kRows - 1 - row) * kRowPixels + (kRowPixels - 1);
        for (uint32_t pixel = 0; pixel < kRowPixels; ++pixel, --out) {
            const uint32_t mask = load<uint8_t>(kPixelMasks + pixel);
            const uint32_t bits = load<uint8_t>(source + static_cast<uint32_t>(row));
            picture.pixel[out] = (bits & mask) != 0 ? kSet : kClear;
        }
    }
}

void bitmap_expand_rows(uint32_t offset, uint32_t destination) {
    VmuPicture picture;
    expand_bitmap(offset, picture);
    for (uint32_t i = 0; i < VmuPicture::kBytes; ++i) store<uint8_t>(destination + i, picture.pixel[i]);
}

// Mirrors a 48 x 32 byte image left to right in place.
void bitmap_mirror_rows(uint32_t image) {
    constexpr uint32_t kRow = VmuPicture::kRowBytes;
    for (uint32_t row = image; row < image + VmuPicture::kBytes; row += kRow) {
        for (uint32_t left = 0, right = kRow - 1; left < right; ++left, --right) {
            const uint8_t pixel = load<uint8_t>(row + left);
            store<uint8_t>(row + left, load<uint8_t>(row + right));
            store<uint8_t>(row + right, pixel);
        }
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10C554, bitmap_expand_rows, game::gfx::bitmap_expand_rows)
VS2_GAME_FUNCTION(0x0C10C6FC, bitmap_mirror_rows, game::gfx::bitmap_mirror_rows)
