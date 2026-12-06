// The graphics library's debug text: a printf into the text buffer at 0C1AC214, printed at the text cursor as one
// sprite per character, sent to the tile accelerator through the store queues.
//
// The text state (0C1AC414..0C1AC428): flags (bit 0: a line break returns to the left margin, else to 0), the
// cursor x and y, the character width and line height, and the left margin. The glyph table at 0C1AC4B0 holds two
// halfwords per character code (signed, the code is a signed byte). In the vertical screen mode (0C18A780 set) the
// sprites are laid out rotated: x and y are swapped and y counts from the bottom of the screen (0C1BED48).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kTextBuffer = 0x0C1AC214;
constexpr uint32_t kTextFlags = 0x0C1AC414, kReturnToMargin = 0x1;
constexpr uint32_t kCursorX = 0x0C1AC418, kCursorY = 0x0C1AC41C;
constexpr uint32_t kCharWidth = 0x0C1AC420, kLineHeight = 0x0C1AC424, kLeftMargin = 0x0C1AC428;
constexpr uint32_t kSpriteHeader = 0x0C1AC470;     // the sprite list's polygon header words (+20: list selector)
constexpr uint32_t kHeaderWords = 5, kListSelector = 20;
constexpr uint32_t kGlyphs = 0x0C1AC4B0;
constexpr uint32_t kVerticalScreen = 0x0C18A780;
constexpr uint32_t kTextDepth = 0x0C18A784;        // float: the sprites' z
constexpr uint32_t kScreenHeight = 0x0C1BED48;     // halfword
constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportX0 = 0x0C18A8BC, kViewportY0 = 0x0C18A8C0;
constexpr uint32_t kListHeads = 0x0C20F398;        // pointer to the display-list head words

constexpr uint32_t kQacr0 = 0xFF000038, kQacr1 = 0xFF00003C;
constexpr uint32_t kQueueArea = 0xE0000000, kAddressBits = 0x03FFFFFF, kAreaBits = 0xFC000000;
constexpr uint32_t kQueueBytes = 32;
constexpr uint32_t kVertexEnd = 0xF0000000;        // TA parameter control word: end of strip vertex
constexpr uint32_t kOneBits = 0x3F800000;          // the bits of 1.0f, ORed into two texture words

constexpr uint32_t kFormatText = 0x0C03CE80;       // vsprintf-like (buffer, format, arguments)
constexpr uint32_t kPrintString = 0x0C027E50;      // gfx_setup_store_queue_and_submit_sprite_header (below)
constexpr uint32_t kSubmitGlyph = 0x0C027CB0;      // gfx_submit_sprite_quad_to_store_queue (below)

float to_float(uint32_t value) { return static_cast<float>(static_cast<int32_t>(value)); }

// The character code repeated in the four bytes (sign bits included).
uint32_t repeated_code(uint32_t code) { return code << 16 << 8 | code << 16 | code << 8 | code; }

}  // namespace

// gfx_submit_sprite_quad_to_store_queue: writes the two 32-byte halves of a character sprite at (x, y) to the store
// queue at `queue`, sending each (pref), and returns the queue address after them. The original is a leaf with
// seven saved registers and a 20-byte frame.
uint32_t gfx_submit_glyph(uint32_t x, uint32_t y, uint32_t code, uint32_t queue) {
    const uint32_t charWidth = load<uint32_t>(kCharWidth), lineHeight = load<uint32_t>(kLineHeight);
    const float z = load<float>(kTextDepth);
    const uint32_t glyph = kGlyphs + 2 * signed_index(static_cast<int8_t>(code));
    const float width = to_float(charWidth);
    const uint32_t character = signed_index(static_cast<int8_t>(code));
    const uint32_t first = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(glyph)));
    const uint32_t second = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(glyph + 2)));
    const uint32_t next = queue + kQueueBytes;
    if (load<uint32_t>(kVerticalScreen) == 0) {
        const float left = to_float(x), top = to_float(y);
        const float right = left + width;
        const float bottom = top + to_float(lineHeight);
        g_cpu.fpul = lineHeight;
        store<uint32_t>(queue, kVertexEnd);
        store<float>(queue + 4, left);
        store<float>(queue + 8, top);
        store<float>(queue + 12, z);
        store<float>(queue + 16, right);
        store<float>(queue + 20, top);
        store<float>(queue + 24, z);
        store<float>(queue + 28, right);
        mem_pref(queue);
        store<float>(next, bottom);
        store<float>(next + 4, z);
        store<float>(next + 8, left);
        store<float>(next + 12, bottom);
        store<uint32_t>(next + 16, repeated_code(character));
        store<uint32_t>(next + 20, first);
        store<uint32_t>(next + 24, first | kOneBits);
        store<uint32_t>(next + 28, second | kOneBits);
    } else {
        const uint32_t flipped = 0 - y - lineHeight + static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kScreenHeight)));
        const float top = to_float(flipped);
        const float bottom = top + to_float(lineHeight);
        const float left = to_float(x);
        const float right = left + width;
        g_cpu.fpul = x;
        store<uint32_t>(queue, kVertexEnd);
        store<float>(queue + 4, top);
        store<float>(queue + 8, left);
        store<float>(queue + 12, z);
        store<float>(queue + 16, bottom);
        store<float>(queue + 20, left);
        store<float>(queue + 24, z);
        store<float>(queue + 28, bottom);
        mem_pref(queue);
        store<float>(next, right);
        store<float>(next + 4, z);
        store<float>(next + 8, top);
        store<float>(next + 12, right);
        store<uint32_t>(next + 16, repeated_code(character));
        store<uint32_t>(next + 20, second);
        store<uint32_t>(next + 24, first);
        store<uint32_t>(next + 28, first | kOneBits);
    }
    mem_pref(next);
    return next + kQueueBytes;
}

// gfx_setup_store_queue_and_submit_sprite_header: prints `text` at the text cursor. The store queues are pointed at
// the current list (the first or the third display-list head word, by the header's list selector), the sprite
// header goes first, then one sprite per character; a space only advances, a line feed goes to the next line and
// back to the margin (or 0), a carriage return only back. The cursor and the list's head word are updated; returns
// the new head word. The original keeps five registers, pr and the list offset on the stack (28 bytes).
uint32_t gfx_print_text(uint32_t text) {
    GuestFrame frame(28);
    const uint32_t listOffset = load<uint32_t>(kSpriteHeader + kListSelector) != 0 ? 0 : 8;
    store<uint32_t>(frame[0], listOffset);
    const uint32_t head = load<uint32_t>(load<uint32_t>(kListHeads) + listOffset);
    const uint32_t returnToMargin = load<uint32_t>(kTextFlags) & kReturnToMargin;
    uint32_t x = load<uint32_t>(kCursorX), y = load<uint32_t>(kCursorY);
    const uint32_t area = head >> 24;
    store<uint32_t>(kQacr0, area);
    store<uint32_t>(kQacr1, area);
    uint32_t queue = (head & kAddressBits) | kQueueArea;
    for (uint32_t i = 0; i < kHeaderWords; ++i) store<uint32_t>(queue + 4 * i, load<uint32_t>(kSpriteHeader + 4 * i));
    mem_pref(queue);
    queue += kQueueBytes;

    for (;; ++text) {
        const int8_t code = load<int8_t>(text);
        if (code == 0) break;
        loop_back_edge(0x0C027F20);
        if (code == ' ') {
            x += load<uint32_t>(kCharWidth);
            continue;
        }
        const uint32_t margin = load<uint32_t>(kLeftMargin);
        if (code == '\n') {
            x = returnToMargin != 0 ? margin : 0;
            y += load<uint32_t>(kLineHeight);
        } else if (code == '\r') {
            x = returnToMargin != 0 ? margin : 0;
        } else {
            queue = call_game<uint32_t>(kSubmitGlyph, x, y, signed_index(code), queue);
            x += load<uint32_t>(kCharWidth);
        }
    }
    store<uint32_t>(kCursorX, x);
    store<uint32_t>(kCursorY, y);
    const uint32_t headWord = load<uint32_t>(frame[0]) + load<uint32_t>(kListHeads);
    const uint32_t updated = (load<uint32_t>(headWord) & kAreaBits) | (queue & kAddressBits);
    store<uint32_t>(headWord, updated);
    return updated;
}

// gfx_fetch_state_block_and_apply_registers: printf for the debug text. Every argument is on the stack (format
// first); they are formatted into the text buffer, which is then printed. Returns 0.
uint32_t gfx_debug_printf() {
    const uint32_t entrySp = g_cpu.r[15];
    const uint32_t format = stack_argument(0);
    // The arguments after the format, at the first word-aligned address above it.
    const uint32_t arguments = ((entrySp + 4) & 3) == 0 ? entrySp + 4 : entrySp + 8;
    GuestFrame frame(4);   // pr
    call_game(kFormatText, kTextBuffer, format, arguments);
    call_game(kPrintString, kTextBuffer);
    return 0;
}

// gfx_update_viewport_from_window: puts the text cursor (and the left margin) at column `column`, row `row` in
// character cells, offset by the viewport origin; in the vertical screen mode by the other origin and counted from
// the bottom. MACL is saved and restored around the products.
void gfx_text_locate(uint32_t column, uint32_t row) {
    SavedMacl savedMacl;
    const float cellX = to_float(multiply_32(column, load<uint32_t>(kCharWidth)));
    if (load<uint32_t>(kVerticalScreen) == 0) {
        const uint32_t x = op_ftrc(cellX + load<float>(kViewportX0));
        store<uint32_t>(kCursorX, x);
        store<uint32_t>(kLeftMargin, x);
        const float cellY = to_float(multiply_32(row, load<uint32_t>(kLineHeight)));
        const uint32_t y = op_ftrc(cellY + load<float>(kViewportY0));
        g_cpu.fpul = y;
        store<uint32_t>(kCursorY, y);
    } else {
        const uint32_t x = op_ftrc(cellX + load<float>(kViewportY0));
        store<uint32_t>(kCursorX, x);
        store<uint32_t>(kLeftMargin, x);
        const uint32_t cellY = multiply_32(row, load<uint32_t>(kLineHeight)) +
                               static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kScreenHeight)));
        const uint32_t y = op_ftrc(to_float(cellY) - load<float>(kViewportX0) - load<float>(kViewportWidth));
        g_cpu.fpul = y;
        store<uint32_t>(kCursorY, y);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C027CB0, gfx_submit_sprite_quad_to_store_queue, game::gfx::gfx_submit_glyph)
VS2_GAME_FUNCTION(0x0C027E50, gfx_setup_store_queue_and_submit_sprite_header, game::gfx::gfx_print_text)
VS2_GAME_FUNCTION(0x0C028050, gfx_fetch_state_block_and_apply_registers, game::gfx::gfx_debug_printf)
VS2_GAME_FUNCTION(0x0C027FB0, gfx_update_viewport_from_window, game::gfx::gfx_text_locate)
