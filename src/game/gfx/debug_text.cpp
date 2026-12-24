// The graphics library's debug text: a printf into the text buffer at 0C1AC214, printed at the text cursor as one
// sprite per character, sent to the tile accelerator through the store queues.
//
// The text state (0C1AC414..0C1AC428): flags (bit 0: a line break returns to the left margin, else to 0), the
// cursor x and y, the character width and line height, and the left margin. The glyph table at 0C1AC4B0 holds two
// halfwords per character code (signed, the code is a signed byte). In the vertical screen mode (0C18A780 set) the
// sprites are laid out rotated: x and y are swapped and y counts from the bottom of the screen (0C1BED48).
#include <cstdint>
#include <iterator>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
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

float to_float(uint32_t value) { return static_cast<float>(static_cast<int32_t>(value)); }

// The character code repeated in the four bytes (sign bits included).
uint32_t repeated_code(uint32_t code) { return code << 16 << 8 | code << 16 | code << 8 | code; }

}  // namespace

// gfx_submit_sprite_quad_to_store_queue: writes the two 32-byte halves of a character sprite at (x, y) to the store
// queue at `queue`, sending each (pref), and returns the queue address after them. The original is a leaf with
// seven saved registers and a 20-byte frame.
uint32_t gfx_submit_glyph(uint32_t x, uint32_t y, uint32_t code, uint32_t queue) {
    const uint32_t charWidth = bus::load<uint32_t>(kCharWidth), lineHeight = bus::load<uint32_t>(kLineHeight);
    const float z = bus::load<float>(kTextDepth);
    const uint32_t glyph = kGlyphs + 2 * signed_index(static_cast<int8_t>(code));
    const float width = to_float(charWidth);
    const uint32_t character = signed_index(static_cast<int8_t>(code));
    const uint32_t first = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(glyph)));
    const uint32_t second = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(glyph + 2)));
    const uint32_t next = queue + kQueueBytes;
    if (bus::load<uint32_t>(kVerticalScreen) == 0) {
        const float left = to_float(x), top = to_float(y);
        const float right = left + width;
        const float bottom = top + to_float(lineHeight);
        g_cpu.fpul = lineHeight;
        bus::store<uint32_t>(queue, kVertexEnd);
        bus::store<float>(queue + 4, left);
        bus::store<float>(queue + 8, top);
        bus::store<float>(queue + 12, z);
        bus::store<float>(queue + 16, right);
        bus::store<float>(queue + 20, top);
        bus::store<float>(queue + 24, z);
        bus::store<float>(queue + 28, right);
        mem_pref(queue);
        bus::store<float>(next, bottom);
        bus::store<float>(next + 4, z);
        bus::store<float>(next + 8, left);
        bus::store<float>(next + 12, bottom);
        bus::store<uint32_t>(next + 16, repeated_code(character));
        bus::store<uint32_t>(next + 20, first);
        bus::store<uint32_t>(next + 24, first | kOneBits);
        bus::store<uint32_t>(next + 28, second | kOneBits);
    } else {
        const uint32_t flipped = 0 - y - lineHeight + static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(kScreenHeight)));
        const float top = to_float(flipped);
        const float bottom = top + to_float(lineHeight);
        const float left = to_float(x);
        const float right = left + width;
        g_cpu.fpul = x;
        bus::store<uint32_t>(queue, kVertexEnd);
        bus::store<float>(queue + 4, top);
        bus::store<float>(queue + 8, left);
        bus::store<float>(queue + 12, z);
        bus::store<float>(queue + 16, bottom);
        bus::store<float>(queue + 20, left);
        bus::store<float>(queue + 24, z);
        bus::store<float>(queue + 28, bottom);
        mem_pref(queue);
        bus::store<float>(next, right);
        bus::store<float>(next + 4, z);
        bus::store<float>(next + 8, top);
        bus::store<float>(next + 12, right);
        bus::store<uint32_t>(next + 16, repeated_code(character));
        bus::store<uint32_t>(next + 20, second);
        bus::store<uint32_t>(next + 24, first);
        bus::store<uint32_t>(next + 28, first | kOneBits);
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
    const uint32_t listOffset = bus::load<uint32_t>(kSpriteHeader + kListSelector) != 0 ? 0 : 8;
    const uint32_t head = bus::load<uint32_t>(bus::load<uint32_t>(kListHeads) + listOffset);
    const uint32_t returnToMargin = bus::load<uint32_t>(kTextFlags) & kReturnToMargin;
    uint32_t x = bus::load<uint32_t>(kCursorX), y = bus::load<uint32_t>(kCursorY);
    const uint32_t area = head >> 24;
    bus::store<uint32_t>(kQacr0, area);
    bus::store<uint32_t>(kQacr1, area);
    uint32_t queue = (head & kAddressBits) | kQueueArea;
    for (uint32_t i = 0; i < kHeaderWords; ++i) bus::store<uint32_t>(queue + 4 * i, bus::load<uint32_t>(kSpriteHeader + 4 * i));
    mem_pref(queue);
    queue += kQueueBytes;

    for (;; ++text) {
        const int8_t code = bus::load<int8_t>(text);
        if (code == 0) break;
        loop_back_edge(0x0C027F20);
        if (code == ' ') {
            x += bus::load<uint32_t>(kCharWidth);
            continue;
        }
        const uint32_t margin = bus::load<uint32_t>(kLeftMargin);
        if (code == '\n') {
            x = returnToMargin != 0 ? margin : 0;
            y += bus::load<uint32_t>(kLineHeight);
        } else if (code == '\r') {
            x = returnToMargin != 0 ? margin : 0;
        } else {
            queue = call::gfx_submit_sprite_quad_to_store_queue(x, y, signed_index(code), queue);
            x += bus::load<uint32_t>(kCharWidth);
        }
    }
    bus::store<uint32_t>(kCursorX, x);
    bus::store<uint32_t>(kCursorY, y);
    const uint32_t headWord = listOffset + bus::load<uint32_t>(kListHeads);
    const uint32_t updated = (bus::load<uint32_t>(headWord) & kAreaBits) | (queue & kAddressBits);
    bus::store<uint32_t>(headWord, updated);
    return updated;
}

// gfx_fetch_state_block_and_apply_registers: printf for the debug text. The
// text is formatted into the text buffer, which is then printed. Returns 0.
uint32_t gfx_debug_printf(PrintfWords text) {
    const GuestFrame values(sizeof text.values);   // the formatter takes the values' address
    for (uint32_t i = 0; i < std::size(text.values); ++i) bus::store<uint32_t>(values[4 * i], text.values[i]);
    call::engine_clear_block_helper(kTextBuffer, text.format, values[0]);
    call::gfx_setup_store_queue_and_submit_sprite_header(kTextBuffer);
    return 0;
}

// gfx_update_viewport_from_window: puts the text cursor (and the left margin) at column `column`, row `row` in
// character cells, offset by the viewport origin; in the vertical screen mode by the other origin and counted from
// the bottom. MACL is saved and restored around the products.
void gfx_text_locate(uint32_t column, uint32_t row) {
    SavedMacl savedMacl;
    const float cellX = to_float(multiply_32(column, bus::load<uint32_t>(kCharWidth)));
    if (bus::load<uint32_t>(kVerticalScreen) == 0) {
        const uint32_t x = op_ftrc(cellX + bus::load<float>(kViewportX0));
        bus::store<uint32_t>(kCursorX, x);
        bus::store<uint32_t>(kLeftMargin, x);
        const float cellY = to_float(multiply_32(row, bus::load<uint32_t>(kLineHeight)));
        const uint32_t y = op_ftrc(cellY + bus::load<float>(kViewportY0));
        g_cpu.fpul = y;
        bus::store<uint32_t>(kCursorY, y);
    } else {
        const uint32_t x = op_ftrc(cellX + bus::load<float>(kViewportY0));
        bus::store<uint32_t>(kCursorX, x);
        bus::store<uint32_t>(kLeftMargin, x);
        const uint32_t cellY = multiply_32(row, bus::load<uint32_t>(kLineHeight)) +
                               static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(kScreenHeight)));
        const uint32_t y = op_ftrc(to_float(cellY) - bus::load<float>(kViewportX0) - bus::load<float>(kViewportWidth));
        g_cpu.fpul = y;
        bus::store<uint32_t>(kCursorY, y);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C027CB0, gfx_submit_sprite_quad_to_store_queue, game::gfx::gfx_submit_glyph)
VS2_GAME_FUNCTION(0x0C027E50, gfx_setup_store_queue_and_submit_sprite_header, game::gfx::gfx_print_text)
VS2_GAME_FUNCTION(0x0C028050, gfx_fetch_state_block_and_apply_registers, game::gfx::gfx_debug_printf)
VS2_GAME_FUNCTION(0x0C027FB0, gfx_update_viewport_from_window, game::gfx::gfx_text_locate)
