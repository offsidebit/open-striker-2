// The HUD's number drawer hud_draw_number_row (options, value, digits, layer, [stack] x, y, frame) and small
// wrappers around it and its sprite tables: each wrapper fixes the number's frame and digit count, narrows its
// arguments as the original does and pushes the position and frame as the three stack words.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "libc/runtime.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;
constexpr uint32_t kSpriteAlloc = 0x0C122798;    // sprite_layer_alloc(layer, x, y, frame)

// Calls the number drawer with (x, y, frame) as its stack words.
void draw_number(uint32_t a, uint32_t value, uint32_t digits, uint32_t b, uint32_t x, uint32_t y, uint32_t frame) {
    GuestFrame stackArguments(12);
    store<uint32_t>(stackArguments[0], x);
    store<uint32_t>(stackArguments[4], y);
    store<uint32_t>(stackArguments[8], frame);
    call_game(kDrawNumberRow, a, value, digits, b);
}

uint32_t signed_byte(uint32_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }

}  // namespace

// hud_draw_number_row @0C0E8BF2: `value` in decimal as digit sprites on `layer`, right to left from (x, y) - the
// fifth and sixth arguments, a signed and an unsigned byte. Digit d is sprite frame `frame` + d (the seventh
// argument, stored as a halfword), and each sprite moves x left by the signed layout width byte of its frame. With
// bit 0 of `options` the number is padded with `frame` (the zero) up to `digits` sprites; a negative value ends
// with the minus sign, frame + 10. Callers pass the result register on, so it is reproduced: the minus sprite, else
// the width byte of the last padding sprite, else 16 when padding was asked for but not needed, else the low 16
// bits of `options`.
int32_t draw_number_row(uint32_t options, int32_t value, uint32_t digits, uint32_t layerArgument) {
    constexpr uint32_t kLayoutTable = kSpriteLayouts, kLayoutEntrySize = 6;
    constexpr uint32_t kFrameIndexMask = 0xFFFFBFFF;
    constexpr uint32_t kPadOption = 1, kMinusOffset = 10;
    constexpr int32_t kBase = 10, kPaddingAsked = 16;
    const int32_t startX = stack_argument<int8_t>(0);
    const uint32_t y = stack_argument<uint8_t>(1);
    const uint32_t frame = stack_argument(2);
    const uint32_t layer = layerArgument & 0xFFFF;
    const auto width_of = [&](uint32_t frameIndex) {
        return LayoutEntry(kLayoutTable + kLayoutEntrySize * (frameIndex & kFrameIndexMask)).width_signed();
    };
    // Saved r8..r13, pr and 24 bytes of locals.
    GuestFrame saved(52);

    const bool negative = value < 0;
    int32_t remaining = negative ? static_cast<int32_t>(0u - static_cast<uint32_t>(value)) : value;
    int32_t x = startX;
    int32_t drawn = 0;
    do {
        const int16_t digitFrame = static_cast<int16_t>(static_cast<uint32_t>(game_mod(remaining, kBase)) + frame);
        remaining = game_div(remaining, kBase);
        call_game(kSpriteAlloc, layer, static_cast<uint32_t>(x) & 0xFF, y, static_cast<int32_t>(digitFrame));
        x -= width_of(static_cast<uint16_t>(digitFrame));
        ++drawn;
    } while (remaining != 0);

    int32_t result = static_cast<int32_t>(options & 0xFFFF);
    if ((options & kPadOption) != 0) {
        result = kPaddingAsked;
        const int32_t padTo = static_cast<int32_t>(digits & 0xFF);
        while (drawn < padTo) {
            call_game(kSpriteAlloc, layer, static_cast<uint32_t>(x) & 0xFF, y, frame);
            ++drawn;
            result = width_of(frame);
            x -= result;
        }
    }
    if (negative) {
        result = call_game<int32_t>(kSpriteAlloc, layer, static_cast<uint32_t>(x) & 0xFF, y, frame + kMinusOffset);
    }
    return result;
}

// hud_draw_centred_number: `value` at (x, y) as two digits (frame 19392), capped at 99;
// below 10 it is moved left by half a digit width (entry 0C1A7118) to stay
// centred.
void draw_centred_number(int32_t value, uint32_t x, uint32_t y) {
    constexpr uint32_t kDigitEntry = 0x0C1A7118;
    constexpr uint32_t kFrame = 19392, kDigits = 2;
    constexpr int32_t kMaxShown = 99, kOneDigit = 10;
    GuestFrame frame(16);    // saved r13, pr, x and y
    if (value < kOneDigit) {
        const int32_t width = LayoutEntry(kDigitEntry).width();
        x -= static_cast<uint32_t>((width + (0 > width ? 1 : 0)) >> 1);
    } else if (value > kMaxShown) {
        value = kMaxShown;
    }
    draw_number(0, static_cast<uint32_t>(value), kDigits, 0, x, y, kFrame);
}

// hud_place_text_sprite: places the sprite of text code `code` (a signed byte,
// table of words at 0C19959C) on `layer` at (x, y), all bytes.
void place_text_sprite(uint32_t x, uint32_t y, uint32_t code, uint32_t layer) {
    constexpr uint32_t kTextSprites = 0x0C19959C;
    tail_call_game(kSpriteAlloc, layer & 0xFF, x & 0xFF, y & 0xFF,
                   load<uint32_t>(kTextSprites + 4 * signed_byte(code)));
}

// hud_draw_capped_count: `value` (a byte, capped at 99) as two digits with frame 18576
// at (x, y) (signed bytes), with `b` (a byte) as the drawer's fourth argument.
void draw_capped_count(uint32_t x, uint32_t y, uint32_t value, uint32_t b) {
    constexpr uint32_t kFrame = 18576, kDigits = 2, kMaxShown = 99;
    GuestFrame frame(20);    // saved pr and 16 bytes of locals
    const uint32_t shown = (value & 0xFF) > kMaxShown ? kMaxShown : (value & 0xFF);
    draw_number(0, shown, kDigits, b & 0xFF, signed_byte(x), signed_byte(y), kFrame);
}

// hud_draw_short_value: `value` (16 bits) as three digits with frame 18586 at (x, y)
// (signed bytes), with `b` (a byte) as the drawer's fourth argument.
void draw_short_value(uint32_t x, uint32_t y, uint32_t value, uint32_t b) {
    constexpr uint32_t kFrame = 18586, kDigits = 3;
    GuestFrame frame(20);    // saved pr and 16 bytes of locals
    draw_number(0, value & 0xFFFF, kDigits, b & 0xFF, signed_byte(x), signed_byte(y), kFrame);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E8BF2, hud_draw_number_row, game::hud::draw_number_row)
VS2_GAME_FUNCTION(0x0C0EAB2C, hud_draw_centred_number, game::hud::draw_centred_number)
VS2_GAME_FUNCTION(0x0C0EB5E0, hud_place_text_sprite, game::hud::place_text_sprite)
VS2_GAME_FUNCTION(0x0C0EBE7A, hud_draw_capped_count, game::hud::draw_capped_count)
VS2_GAME_FUNCTION(0x0C0EBEE4, hud_draw_short_value, game::hud::draw_short_value)
