// Text drawn as sprites: digits, characters and two-digit numbers placed through one of the two sprite layer
// entry points - sprite_layer_alloc (0C122798) or sprite_layer_free_at_position - both called as (layer, x, y, sprite id). The
// "_b" functions are the copies that use the second entry point. Glyph sprite ids are consecutive from 20260 for
// the plain font.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;  // sprite_layer_alloc(layer, x, y, id)
constexpr uint32_t kFreeSpritesAt = 0x0C12287C;  // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kTextLayer = 5;
constexpr int32_t kDigitSprites = 20363;  // sprite id of the digit 0
constexpr int32_t kSpriteDot = 20373, kSpriteBang = 20351;
constexpr int32_t kPlainFont = 20260;  // sprite id of character code 0 in the plain font

uint32_t byte(uint32_t value) { return value & 0xFF; }

// The glyph of the character at `text`: '.' and '!' have their own sprites; other characters come from the
// letter table at 0C19313C (indexed from 'A') or, for the plain font, from consecutive ids.
int32_t glyph(uint32_t text, bool plain_font) {
    constexpr uint32_t kLetterSprites = 0x0C19313C;
    constexpr int32_t kFirstLetter = 'A';
    const int32_t code = load<int8_t>(text);
    if (code == '.') return kSpriteDot;
    if (code == '!') return kSpriteBang;
    if (plain_font) return load<int8_t>(text) + kPlainFont;
    return load<int32_t>(kLetterSprites + 4 * static_cast<uint32_t>(load<int8_t>(text) - kFirstLetter));
}

// Two digits when `value` (a byte) is 10 or more - tens one unit left, units one unit right - else one digit at
// (x, y); sprite ids from a table of s16 (0C140C72 for style 1, else 0C140C86).
void put_number(uint32_t entry, uint32_t x, uint32_t y, uint32_t value, uint32_t style) {
    constexpr uint32_t kStyle1Digits = 0x0C140C72, kOtherDigits = 0x0C140C86;
    constexpr int32_t kBase = 10;
    constexpr uint32_t kFrameBytes = 32;  // six saved registers, pr and the table local
    GuestFrame frame(kFrameBytes);
    const uint32_t column = byte(x), row = byte(y), number = byte(value);
    const uint32_t table = byte(style) == 1 ? kStyle1Digits : kOtherDigits;
    store<uint32_t>(frame[0], table);
    const auto digit_sprite = [&](uint32_t digit) { return static_cast<int32_t>(load<int16_t>(table + 2 * digit)); };
    if (static_cast<int32_t>(number) >= kBase) {
        call_game(entry, kTextLayer, column - 1, row, digit_sprite(game_div(number, kBase)));
        call_game(entry, kTextLayer, column + 1, row, digit_sprite(game_mod(number, kBase)));
    } else {
        const uint32_t table_local = load<uint32_t>(frame[0]);
        call_game(entry, kTextLayer, column, row, static_cast<int32_t>(load<int16_t>(table_local + 2 * number)));
    }
}

}  // namespace

// The digit `digit` at (x, y) (all bytes).
void text_put_digit(uint32_t x, uint32_t y, uint32_t digit) {
    call::sprite_layer_alloc.tail(kTextLayer, byte(x), byte(y), kDigitSprites + static_cast<int32_t>(byte(digit)));
}
void text_clear_digit(uint32_t x, uint32_t y, uint32_t digit) {
    call::sprite_layer_free_at_position.tail(kTextLayer, byte(x), byte(y),
                                             kDigitSprites + static_cast<int32_t>(byte(digit)));
}

// The character at `text` at (x, y).
void text_put_char(uint32_t x, uint32_t y, uint32_t text) {
    call::sprite_layer_alloc.tail(kTextLayer, byte(x), byte(y), glyph(text, false));
}
void text_clear_char(uint32_t x, uint32_t y, uint32_t text) {
    call::sprite_layer_free_at_position.tail(kTextLayer, byte(x), byte(y), glyph(text, true));
}

// Label `index` at (x, y): its sprites from the tables 0C1930D8 (layer 5) and 0C193114 (layer 3), and the frame
// sprite 20360 on layer 0.
void text_clear_label(uint32_t x, uint32_t y, uint32_t index) {
    constexpr uint32_t kLabelSprites = 0x0C1930D8, kLabelShadows = 0x0C193114;
    constexpr uint32_t kShadowLayer = 3, kFrameLayer = 0;
    constexpr int32_t kLabelFrame = 20360;
    constexpr uint32_t kFrameBytes = 24;  // three saved registers, pr, the index and its table offset
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], index);
    store<uint32_t>(frame[4], 4 * index);
    call::sprite_layer_free_at_position(kTextLayer, x, y, load<int32_t>(kLabelSprites + 4 * index));
    call::sprite_layer_free_at_position(kShadowLayer, x, y, load<int32_t>(kLabelShadows + load<uint32_t>(frame[4])));
    call::sprite_layer_free_at_position(kFrameLayer, x, y, kLabelFrame);
}

// The number `value` (0-99) at (x, y) in digit style `style`.
void text_put_number(uint32_t x, uint32_t y, uint32_t value, uint32_t style) {
    put_number(kSpriteAlloc, x, y, value, style);
}
void text_clear_number(uint32_t x, uint32_t y, uint32_t value, uint32_t style) {
    put_number(kFreeSpritesAt, x, y, value, style);
}

// Draws `value` as one or two digit sprites (hud_draw_sprite_alpha, unscaled, depth 0.00196, opacity `alpha`) at
// column `x`, row `y` of the 8-pixel grid - the tens two columns left of `x` - with the digit sprite ids of the
// s16 table 0C12DA2C when `alternate` is set, else 0C12DA18.
void hud_draw_number_alpha(int32_t x, int32_t y, int32_t value, uint32_t alternate, float alpha) {
    constexpr uint32_t kDigits = 0x0C12DA18, kAlternateDigits = 0x0C12DA2C;
    constexpr float kCell = 8.0f, kUnitScale = 1.0f;
    constexpr float kDepth = 0x1.00e6aep-9f;  // 0.00196 as the game stores it (0x3B007357)
    constexpr int32_t kBase = 10, kTensOffset = 2;
    const uint32_t digits = alternate != 0 ? kAlternateDigits : kDigits;
    const float row = static_cast<float>(y) * kCell;
    const auto sprite = [digits](uint32_t digit) { return static_cast<int32_t>(load<int16_t>(digits + 2 * digit)); };
    if (value > 9) {
        GuestFrame frame(36);  // three saved registers, four saved floats, pr and the column
        const float column = static_cast<float>(x - kTensOffset) * kCell;
        const uint32_t tens = static_cast<uint32_t>(game_mod(game_div(value, kBase), kBase));
        call::hud_draw_sprite_alpha(sprite(tens), column, row, kUnitScale, kUnitScale, kDepth, alpha);
    }
    const float column = static_cast<float>(x) * kCell;
    call::hud_draw_sprite_alpha.tail(sprite(static_cast<uint32_t>(game_mod(value, kBase))), column, row, kUnitScale,
                   kUnitScale, kDepth, alpha);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CCCE6, text_put_digit, game::gfx::text_put_digit)
VS2_GAME_FUNCTION(0x0C0CCD0C, text_clear_digit, game::gfx::text_clear_digit)
VS2_GAME_FUNCTION(0x0C0CCA9E, text_put_char, game::gfx::text_put_char)
VS2_GAME_FUNCTION(0x0C0CCB08, text_clear_char, game::gfx::text_clear_char)
VS2_GAME_FUNCTION(0x0C0CCA56, text_clear_label, game::gfx::text_clear_label)
VS2_GAME_FUNCTION(0x0C0CCEC8, text_put_number, game::gfx::text_put_number)
VS2_GAME_FUNCTION(0x0C0CCF8E, text_clear_number, game::gfx::text_clear_number)
VS2_GAME_FUNCTION(0x0C081B8A, hud_draw_number_alpha, game::gfx::hud_draw_number_alpha)
