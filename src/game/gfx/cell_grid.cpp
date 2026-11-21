// Block operations on a byte grid of 48-byte rows (one byte per cell), used by the match screens' panel drawing
// (0C10AEE4..0C10AFB0, which pass rows 14..29). What the cell values mean is not established; 15 is the value the
// 384-word fill helper writes as its pattern byte (0x0F0F0F0F).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// On the block of columns [left, right) and rows [top, bottom) of `grid` (all four bytes; `bottom` and the mode
// byte are the fifth and sixth arguments, on the stack):
//   mode 1 or 3: clears the block and puts two cells of 15 at the middle column (left + right) / 2 of every row but
//                the first and the last;
//   mode 2:      mirrors the block's rows through a zeroed stack copy - cell `column` takes the old cell
//                left + right - column, so the leftmost cell becomes 0 (its source would be `right`, which the copy
//                never receives) and the old rightmost cell is dropped;
//   other modes: nothing.
void cell_grid_apply_block_mode(uint32_t grid, uint32_t leftArgument, uint32_t topArgument, uint32_t rightArgument) {
    constexpr int32_t kRowBytes = 48;
    constexpr uint8_t kBarCell = 15;
    constexpr uint8_t kModeBar = 1, kModeMirror = 2, kModeBarToo = 3;
    constexpr uint32_t kFillWords = 0x0C10CA66;   // util_fill_words_384(buffer, pattern): 0 gives zeros
    // Six saved registers and pr, the top row (+0), the last row (+4) and the 1536-byte copy (+8).
    constexpr uint32_t kFrameBytes = 1572, kCopyOffset = 8;

    const int32_t bottom = static_cast<uint8_t>(stack_argument<uint32_t>(0));
    const uint8_t mode = static_cast<uint8_t>(stack_argument<uint32_t>(1));
    const int32_t left = static_cast<uint8_t>(leftArgument);
    const int32_t top = static_cast<uint8_t>(topArgument);
    const int32_t right = static_cast<uint8_t>(rightArgument);
    const auto cell = [&](uint32_t base, int32_t row, int32_t column) {
        return base + static_cast<uint32_t>(kRowBytes * row + column);
    };

    GuestFrame frame(kFrameBytes);
    if (mode == kModeBar || mode == kModeBarToo) {
        const int32_t middle = (left + right) / 2;
        for (int32_t row = top; row < bottom; ++row) {
            for (int32_t column = left; column < right; ++column) store<uint8_t>(cell(grid, row, column), 0);
            if (row != top && row != bottom - 1) {
                store<uint8_t>(cell(grid, row, middle), kBarCell);
                store<uint8_t>(cell(grid, row, middle) + 1, kBarCell);
            }
        }
    } else if (mode == kModeMirror) {
        const uint32_t copy = frame[kCopyOffset];
        call_game(kFillWords, copy, 0u);
        for (int32_t row = top; row < bottom; ++row) {
            for (int32_t column = left; column < right; ++column) {
                store<uint8_t>(cell(copy, row, left + right - column), load<uint8_t>(cell(grid, row, column)));
            }
        }
        for (int32_t row = top; row < bottom; ++row) {
            for (int32_t column = left; column < right; ++column) {
                store<uint8_t>(cell(grid, row, column), load<uint8_t>(cell(copy, row, column)));
            }
        }
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10C932, cell_grid_apply_block_mode, game::gfx::cell_grid_apply_block_mode)
