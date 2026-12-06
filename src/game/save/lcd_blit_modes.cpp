// Katana SDK (libshinobi): the VMU LCD blits without a flip, and with a vertical or a horizontal flip (the one that
// flips both ways is in lcd_blit_flip.cpp). The source holds one byte per pixel (a pixel is lit when bit 3 is set),
// 32 rows of 48 bytes; the destination is the LCD's bit image, 32 rows of 6 bytes. Each returns the last pixel byte
// it read, sign-extended - the original leaves it in r0 and the blit dispatcher returns it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kImageBytes = 192, kRows = 32, kBytesPerRow = 6, kPixelsPerByte = 8;
constexpr uint8_t kLitBit = 8;
constexpr uint32_t kFirstPixelHigh = 0x80, kFirstPixelLow = 1;

// One image byte from the next eight pixels: the first pixel's bit is bit 7 and each next one the bit below (with
// `highFirst`), or bit 0 and each next one the bit above. `loopHead` is the pixel loop's back-edge target.
uint8_t pack_pixels(uint32_t& pixels, uint32_t& last, bool highFirst, uint32_t loopHead) {
    uint32_t bits = 0, mask = highFirst ? kFirstPixelHigh : kFirstPixelLow;
    for (uint32_t pixel = kPixelsPerByte; pixel != 0; --pixel) {
        last = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pixels++)));
        if (last & kLitBit) bits |= mask;
        mask = highFirst ? mask >> 1 : mask << 1;
        if (pixel > 1) loop_back_edge(loopHead);
    }
    return static_cast<uint8_t>(bits);
}

}  // namespace

// pdVmsLcdBltAsm @0C049AF2: (image, pixels), the 192 image bytes in order; the first pixel of a byte lands in bit 7.
uint32_t lcd_blit(uint32_t image, uint32_t pixels) {
    uint32_t last = 0;
    for (uint32_t index = kImageBytes; index != 0; --index) {
        store<uint8_t>(image++, pack_pixels(pixels, last, true, 0x0C049AFA));
        if (index > 1) loop_back_edge(0x0C049AF4);
    }
    return last;
}

// pdVmsLcdBltAsmFlipV @0C049A68: (image, pixels), the rows from the last one up; the first pixel of a byte lands in
// bit 7.
uint32_t lcd_blit_flip_vertical(uint32_t image, uint32_t pixels) {
    uint32_t out = image + kImageBytes - kBytesPerRow;
    uint32_t last = 0;
    for (uint32_t row = kRows; row != 0; --row) {
        for (uint32_t index = kBytesPerRow; index != 0; --index) {
            store<uint8_t>(out++, pack_pixels(pixels, last, true, 0x0C049A76));
            if (index > 1) loop_back_edge(0x0C049A70);
        }
        out -= 2 * kBytesPerRow;
        if (row > 1) loop_back_edge(0x0C049A6E);
    }
    return last;
}

// pdVmsLcdBltAsmFlipH @0C049A9A: (image, pixels), each row's bytes from its last one back; the first pixel of a byte
// lands in bit 0.
uint32_t lcd_blit_flip_horizontal(uint32_t image, uint32_t pixels) {
    uint32_t out = image + kBytesPerRow - 1;
    uint32_t last = 0;
    for (uint32_t row = kRows; row != 0; --row) {
        for (uint32_t index = kBytesPerRow; index != 0; --index) {
            store<uint8_t>(out--, pack_pixels(pixels, last, false, 0x0C049AA6));
            if (index > 1) loop_back_edge(0x0C049AA0);
        }
        out += 2 * kBytesPerRow;
        if (row > 1) loop_back_edge(0x0C049A9E);
    }
    return last;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C049AF2, pdVmsLcdBltAsm, game::save::lcd_blit)
VS2_GAME_FUNCTION(0x0C049A68, pdVmsLcdBltAsmFlipV, game::save::lcd_blit_flip_vertical)
VS2_GAME_FUNCTION(0x0C049A9A, pdVmsLcdBltAsmFlipH, game::save::lcd_blit_flip_horizontal)
