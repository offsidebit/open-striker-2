// Drawing part of an expanded bitmap (bitmap_expand.cpp) into a 48 x 32 byte-per-pixel screen, the memory card
// LCD image the match's text effects build.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kExpandRows = 0x0C10C554;  // bitmap_expand_rows(offset, destination)
constexpr int32_t kImageWidth = 48;           // the expanded bitmap, seen as 32 rows of 48 bytes
constexpr int32_t kScreenWidth = 48, kScreenHeight = 32;
constexpr uint32_t kImageInFrame = 24;        // the expanded bitmap lives in the original's frame from +24
constexpr uint8_t kSetPixel = 15;

}  // namespace

// text_put_string_block @0C10CA8C: expands the bitmap at `offset` and copies its rectangle (left, top) up to
// (right, bottom) (exclusive; the first two stack bytes) to the screen with its corner at (screenX, screenY) (stack
// words 2 and 3). With the fifth stack byte set only lit pixels are drawn, as 15; otherwise every pixel is copied.
// Pixels left of the screen are skipped, a row stops at the right edge or above the screen, and the whole copy stops
// at the first row below the screen.
void put_string_block(uint32_t offset, uint32_t screen, uint32_t leftArgument, uint32_t topArgument) {
    const int32_t right = stack_argument<uint8_t>(0);
    const int32_t bottom = stack_argument<uint8_t>(1);
    const int32_t screenX = stack_argument<int32_t>(2);
    const int32_t screenY = stack_argument<int32_t>(3);
    const bool litOnly = stack_argument<int8_t>(4) != 0;
    GuestFrame frame(1588);   // six registers, pr and 1560 bytes of locals (the bitmap from +24)
    const uint32_t image = frame[kImageInFrame];
    call_game(kExpandRows, offset, image);

    const int32_t left = static_cast<uint8_t>(leftArgument), top = static_cast<uint8_t>(topArgument);
    const int32_t shiftX = screenX - left, shiftY = screenY - top;
    for (int32_t y = top; y < bottom; ++y) {
        const int32_t row = shiftY + y;
        uint32_t source = image + static_cast<uint32_t>(kImageWidth * y + left);
        uint32_t target = screen + static_cast<uint32_t>(kScreenWidth * row + shiftX + left);
        for (int32_t x = left; x < right; ++x, ++source, ++target) {
            const int32_t column = shiftX + x;
            if (row >= kScreenHeight) return;
            if (column >= kScreenWidth) break;
            if (row < 0) break;
            if (column < 0) continue;
            if (!litOnly) {
                store<uint8_t>(target, load<uint8_t>(source));
            } else if (load<int8_t>(source) != 0) {
                store<uint8_t>(target, kSetPixel);
            }
        }
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10CA8C, text_put_string_block, game::gfx::put_string_block)
