// 1-bit bitmaps (the text/logo bitmaps at 0C19A4C8) expanded to one byte per pixel, and the horizontal mirror of
// such an expanded image.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Expands 192 rows of one byte (8 pixels) from the bitmap at 0C19A4C8 + `offset` into 8-byte rows at
// `destination`, upside down and mirrored: row r goes to row 191 - r, pixel i (mask table 0C19ED89) to byte 7 - i.
// Set pixels become 15, clear ones 0.
void bitmap_expand_rows(uint32_t offset, uint32_t destination) {
    constexpr uint32_t kBitmaps = 0x0C19A4C8;
    constexpr uint32_t kPixelMasks = 0x0C19ED89;   // one mask byte per pixel of a row
    constexpr int32_t kRows = 192;
    constexpr uint32_t kRowPixels = 8;
    constexpr uint8_t kSet = 15, kClear = 0;
    const uint32_t source = kBitmaps + offset;
    for (int32_t row = 0; row < kRows; ++row) {
        uint32_t out = static_cast<uint32_t>(kRows - 1 - row) * kRowPixels + destination + (kRowPixels - 1);
        for (uint32_t pixel = 0; pixel < kRowPixels; ++pixel, --out) {
            const uint32_t mask = load<uint8_t>(kPixelMasks + pixel);
            const uint32_t bits = load<uint8_t>(source + static_cast<uint32_t>(row));
            store<uint8_t>(out, (bits & mask) != 0 ? kSet : kClear);
        }
    }
}

// Mirrors a 48 x 32 byte image left to right in place: it is copied to the stack first (1536 bytes, with the
// 384-word copier), then each row is written back reversed.
void bitmap_mirror_rows(uint32_t image) {
    constexpr uint32_t kCopyWords384 = 0x0C10C6E6;   // util_copy_words_384(source, destination)
    constexpr int32_t kImageBytes = 1536, kRowBytes = 48;
    constexpr uint32_t kSavedBytes = 12;              // saved r11, r12 and pr, above the copy
    GuestFrame frame(kSavedBytes + kImageBytes);
    const uint32_t copy = frame[0];
    call_game(kCopyWords384, image, copy);
    uint32_t out = image;
    for (int32_t row = 0; row < kImageBytes; row += kRowBytes) {
        uint32_t in = static_cast<uint32_t>(row) + copy + (kRowBytes - 1);
        for (int32_t column = 0; column < kRowBytes; ++column) store<uint8_t>(out++, load<uint8_t>(in--));
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10C554, bitmap_expand_rows, game::gfx::bitmap_expand_rows)
VS2_GAME_FUNCTION(0x0C10C6FC, bitmap_mirror_rows, game::gfx::bitmap_mirror_rows)
