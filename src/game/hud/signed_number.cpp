// A number of up to three digits drawn right-aligned at (x, y) with digit sprites (hud_draw_sprite_alpha, unscaled,
// opaque, depth 0.00198), optionally with its sign in front; the match setup and match select screens use it for
// goal differences.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDigitSprites = 0x0C12DBF0;      // s16 sprite per digit 0..9
constexpr uint32_t kPlusSprite = 19749, kMinusSprite = 19747;
constexpr int32_t kLargest = 999;
constexpr float kDepth = 0x1.0385c4p-9f;   // 0.00197999971 (0x3B01C2E2)
static_assert(__builtin_bit_cast(uint32_t, kDepth) == 0x3B01C2E2u);

void draw_sprite(uint32_t sprite, float x, float y) {
    call_game(kDrawSpriteAlpha, sprite, x, y, 1.0f, 1.0f, kDepth, 1.0f);
}

void draw_digit(int32_t digit, float x, float y) {
    const uint32_t sprite =
        static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kDigitSprites + 2 * static_cast<uint32_t>(digit))));
    draw_sprite(sprite, x, y);
}

int32_t magnitude(int32_t value) { return value >= 0 ? value : static_cast<int32_t>(0u - static_cast<uint32_t>(value)); }

}  // namespace

// hud_draw_sprite_grid_div: `value` with the sign sprite when `showSign` is nonzero (none for 0). A value beyond
// +-999 is drawn as 999 - the original clamps negative values to +999 too. The sign sits 12 units left of the first
// digit and the digits 12 units apart, ending at x (three digits), x - 4 (two) or x - 10 (one).
void draw_signed_number(int32_t value, uint32_t showSign, float x, float y) {
    const GuestFrame frame(40);   // r9..r13, fr12..fr15 and pr
    uint32_t sign = 0;
    if (showSign != 0) {
        if (value > 0)
            sign = kPlusSprite;
        else if (value < 0)
            sign = kMinusSprite;
    }
    if (magnitude(value) > kLargest) value = kLargest;
    const int32_t shown = magnitude(value);
    if (shown >= 100) {
        if ((sign & 0xFFFF) != 0) draw_sprite(sign, x + -36.0f, y);
        draw_digit(game_mod(game_div(shown, 100), 10), x + -24.0f, y);
        draw_digit(game_mod(game_div(shown, 10), 10), x + -12.0f, y);
        draw_digit(game_mod(shown, 10), x, y);
    } else if (shown >= 10) {
        if ((sign & 0xFFFF) != 0) draw_sprite(sign, x + -28.0f, y);
        draw_digit(game_mod(game_div(shown, 10), 10), x + -16.0f, y);
        draw_digit(game_mod(shown, 10), x + -4.0f, y);
    } else {
        if ((sign & 0xFFFF) != 0) draw_sprite(sign, x + -22.0f, y);
        draw_digit(game_mod(shown, 10), x + -10.0f, y);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C083FC2, hud_draw_sprite_grid_div, game::hud::draw_signed_number)
