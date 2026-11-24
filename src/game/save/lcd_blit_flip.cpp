// Katana SDK (libshinobi): the VMU LCD blit that flips the picture both ways. The source holds one byte per pixel
// (a pixel is lit when bit 3 is set), 32 rows of 48 bytes; the destination is the LCD's bit image, 32 rows of 6
// bytes, written backwards from the end so the picture is mirrored in both directions.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kImageBytes = 192, kRows = 32, kBytesPerRow = 6, kPixelsPerByte = 8;
constexpr uint8_t kLitBit = 8;

}  // namespace

// pdVmsLcdBltAsmFlipHV @0C049AC6: (image, pixels). The first pixel of a byte lands in its bit 0. The original leaves
// the last pixel byte it read, sign-extended, in r0, and the blit dispatcher returns it as its result.
uint32_t lcd_blit_flip_both(uint32_t image, uint32_t pixels) {
    uint32_t out = image + kImageBytes;
    uint32_t last = 0;
    for (uint32_t row = kRows; row != 0; --row) {
        for (uint32_t index = kBytesPerRow; index != 0; --index) {
            uint32_t bits = 0, mask = 1;
            for (uint32_t pixel = kPixelsPerByte; pixel != 0; --pixel) {
                last = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pixels++)));
                if (last & kLitBit) bits |= mask;
                mask <<= 1;
                if (pixel > 1) loop_back_edge(0x0C049AD4);
            }
            store<uint8_t>(--out, static_cast<uint8_t>(bits));
            if (index > 1) loop_back_edge(0x0C049ACE);
        }
        if (row > 1) loop_back_edge(0x0C049ACC);
    }
    return last;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C049AC6, pdVmsLcdBltAsmFlipHV, game::save::lcd_blit_flip_both)
