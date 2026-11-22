// A line of banner text drawn as sprites: capital letters, ':' and '!' have glyph sprites, any other character
// only moves the pen. The pen advances by the layout byte +4 (the sprite's width - 1) of each glyph.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// text_print_at(layer, x, y, text): the zero-terminated `text` from column x on row y. Characters are read through
// a byte index, as the original does, so a text of more than 255 characters wraps round to its start.
void text_print_at(uint32_t layer, uint32_t x, uint32_t y, uint32_t text) {
    constexpr uint32_t kFrameBytes = 48;   // r8..r13, pr and 20 bytes of locals
    constexpr uint32_t kSpriteAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, sprite)
    constexpr uint32_t kLetterSprites = 0x0C1996D4;   // words: sprite of 'A'..'Z'
    constexpr uint32_t kLayout = 0x0C1A2A98;          // 6 bytes per sprite frame
    constexpr uint32_t kLayoutBytes = 6, kLayoutAdvance = 4;   // s8: width - 1
    constexpr uint32_t kLayoutFrameMask = 0xBFFF;     // bit 14 of a sprite id is not part of its frame number
    constexpr uint32_t kGapFrame = 3032;              // its advance is used for characters without a glyph
    constexpr uint32_t kColonSprite = 19419, kBangSprite = 19423;

    const GuestFrame frame(kFrameBytes);
    const uint32_t row = y & 0xFF;
    uint32_t pen = x;
    uint8_t index = 0;
    for (;;) {
        const int32_t character = load<int8_t>(text + index++);
        if (character == 0) return;
        uint32_t sprite;
        if (character >= 'A' && character <= 'Z') {
            sprite = load<uint32_t>(kLetterSprites + 4 * static_cast<uint32_t>(character - 'A'));
        } else if (character == ':') {
            sprite = kColonSprite;
        } else if (character == '!') {
            sprite = kBangSprite;
        } else {
            pen += load<int8_t>(kLayout + kLayoutBytes * kGapFrame + kLayoutAdvance);
            continue;
        }
        call_game(kSpriteAlloc, layer, pen & 0xFF, row, sprite);
        const uint32_t layoutFrame = (sprite & 0xFFFF) & kLayoutFrameMask;
        pen += load<int8_t>(kLayout + kLayoutBytes * layoutFrame + kLayoutAdvance);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0E8CE8, text_print_at, game::gfx::text_print_at)
