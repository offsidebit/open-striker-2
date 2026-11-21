// Text drawn into a 48 x 32 one-byte-per-pixel bitmap (the image the matches send to the controller's small screen):
// glyphs are cut out of the expanded font bitmap and the unused area can be recoloured.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {

// Draws up to ten characters of `text` into the bitmap `buffer` (48 bytes a row) at column `x`, row `y`; each
// character is an 8 x 9 pixel cell, 8 columns apart. The stack argument picks the font page ('A' is the first
// character of page 0, 'S' of page 1); that page of the font bitmap is first expanded to one byte per pixel on
// the stack. A character's glyph number is its distance from the page's first character, and a character below it
// ends the text. Glyphs sit six to a row of the font image, 11 pixel rows apart.
void bitmap_draw_text(uint32_t buffer, uint32_t text, uint32_t x, uint32_t y) {
    constexpr uint32_t kPageFirstChars = 0x0C17B61C;     // two bytes: the first character of each page
    constexpr uint32_t kExpandRows = 0x0C10C554;         // bitmap_expand_rows(offset, destination)
    constexpr uint32_t kFirstPageOffset = 5952, kSecondPageOffset = 6144;
    constexpr uint32_t kPageCharBytes = 2;
    constexpr uint32_t kFrameBytes = 1600;               // saved registers, pr, MACL and the locals below
    constexpr uint32_t kTableAt = 28, kImageAt = 32, kRowBytes = 48, kCellPitch = 8;
    constexpr int32_t kMaxChars = 10, kGlyphsPerRow = 6, kGlyphRowPitch = 11, kGlyphRows = 9, kGlyphWidth = 8;
    const uint8_t second_page = stack_argument<uint8_t>(0);
    const SavedMacl saved_macl;
    GuestFrame frame(kFrameBytes);
    copy_bytes(frame[kTableAt], kPageFirstChars, kPageCharBytes);
    call_game(kExpandRows, second_page != 0 ? kSecondPageOffset : kFirstPageOffset, frame[kImageAt]);
    const uint32_t first_char = frame[kTableAt] + second_page;
    for (int32_t i = 0; i < kMaxChars; ++i) {
        const int32_t glyph = static_cast<int32_t>(load<uint8_t>(text + static_cast<uint32_t>(i))) -
                              load<int8_t>(first_char);
        if (glyph < 0) return;
        const int32_t glyph_column = game_mod(glyph, kGlyphsPerRow) * kGlyphWidth;
        const int32_t first_row = game_div(glyph, kGlyphsPerRow) * kGlyphRowPitch + 1;
        uint32_t destination_row = buffer + kCellPitch * static_cast<uint32_t>(i) + x + kRowBytes * y;
        for (int32_t row = first_row; row < first_row + kGlyphRows; ++row, destination_row += kRowBytes) {
            const uint32_t source_row = frame[kImageAt] + kRowBytes * static_cast<uint32_t>(row);
            for (int32_t pixel = 0; pixel < kGlyphWidth; ++pixel) {
                const uint32_t offset = static_cast<uint32_t>(glyph_column + pixel);
                store<uint8_t>(destination_row + static_cast<uint32_t>(pixel), load<uint8_t>(source_row + offset));
            }
        }
    }
}

// Recolours the rectangle [x0, x1) x [y0, y1) of the 48 x 32 bitmap `buffer`: every pixel byte becomes 15 when its
// lowest bit is clear and 0 when it is set (the table at 0C17B61E holds 15, 0). Does nothing when a bound is out of
// range (x1 above 48 or y1 above 32). `y1` is the stack argument.
void bitmap_threshold_rect(uint32_t buffer, uint32_t x0, uint32_t y0, uint32_t x1) {
    constexpr uint32_t kTable = 0x0C17B61E;          // two bytes: the value for a clear and for a set low bit
    constexpr uint32_t kTableBytes = 2;
    constexpr uint32_t kWidth = 48, kHeight = 32;
    constexpr uint32_t kFrameBytes = 28;             // five saved registers, pr and the two-byte table
    const uint8_t y1 = stack_argument<uint8_t>(0);
    GuestFrame frame(kFrameBytes);
    copy_bytes(frame[0], kTable, kTableBytes);
    // The original also tests each bound with a signed compare of a zero-extended byte, which cannot fail.
    const uint32_t first_column = x0 & 0xFF, first_row = y0 & 0xFF, end_column = x1 & 0xFF;
    if (end_column > kWidth || y1 > kHeight) return;
    for (uint32_t row = first_row; row < y1; ++row) {
        for (uint32_t column = first_column; column < end_column; ++column) {
            const uint32_t pixel = buffer + kWidth * row + column;
            store<uint8_t>(pixel, load<uint8_t>(frame[load<uint8_t>(pixel) & 1]));
        }
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10C5BA, bitmap_draw_text, game::gfx::bitmap_draw_text)
VS2_GAME_FUNCTION(0x0C10C890, bitmap_threshold_rect, game::gfx::bitmap_threshold_rect)
