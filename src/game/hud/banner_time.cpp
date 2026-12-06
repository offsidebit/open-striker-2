// A banner line with a time on it: the banner frame, the text at 0C16D880, the minutes and seconds of a count of
// seconds as two-digit numbers (frames from 19406) with the separator sprite 19419 between them, and the text
// again after them. Each item starts where the previous one ends (layout widths of 0C1A2A98).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
constexpr uint32_t kTextPrintAt = 0x0C0E8CE8;       // text_print_at(layer, x, y, text)
// hud_draw_number_row(options, value, digits, layer, [stack] x, y, frame)
constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;
constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0

constexpr uint32_t kBannerText = 0x0C16D880;
constexpr uint32_t kLayouts = 0x0C1A2A98;           // 6-byte layout entries; byte +4 the width
constexpr uint32_t kSeparatorEntry = 18132;         // layout of the separator (the step after each item)
constexpr uint32_t kMinutesWidth = 18340, kSecondsWidth = 18214;   // width bytes
constexpr uint32_t kDigitFrame = 19406, kSeparatorFrame = 19419;
constexpr uint32_t kSecondsPerMinute = 60;
constexpr uint32_t kTwoDigits = 2, kNumberOptions = 1;

uint32_t width_byte(uint32_t offset) { return load<uint8_t>(kLayouts + offset); }
uint32_t separator_width() { return load<uint8_t>(kLayouts + kSeparatorEntry + 4); }

}  // namespace

// hud_draw_banner_with_number: draws the banner frame and, on layer `layer` from (x, y), the text, `seconds` / 60,
// the separator, `seconds` % 60 and the text again (a tail call).
void draw_banner_with_time(uint32_t layer, uint32_t seconds, uint32_t x, uint32_t y) {
    uint32_t column, text;
    {
        GuestFrame frame(32);   // r9..r13, pr; frame[0] the x halfword, then the text; frame[4] the seconds
        store<uint32_t>(frame[4], seconds);
        store<uint16_t>(frame[0], static_cast<uint16_t>(x));
        call_game(kDrawBannerFrame);
        column = load<uint16_t>(frame[0]);
        store<uint32_t>(frame[0], kBannerText);
        call_game(kTextPrintAt, 0u, column, y, kBannerText);

        column += 2 * width_byte(kMinutesWidth) + separator_width();
        const PushedWords minutesRow{kDigitFrame, y, column};
        call_game(kDrawNumberRow, kNumberOptions, game_udiv(load<uint32_t>(frame[4]), kSecondsPerMinute),
                  kTwoDigits, layer);
        column += separator_width();
        call_game<uint32_t>(kSpriteAlloc, layer, column, y & 0xFFFF, kSeparatorFrame);

        column += width_byte(kSecondsWidth) + separator_width();
        const PushedWords secondsRow{kDigitFrame, y, column};
        call_game(kDrawNumberRow, kNumberOptions, game_umod(load<uint32_t>(frame[4]), kSecondsPerMinute),
                  kTwoDigits, layer);
        column += separator_width();
        text = load<uint32_t>(frame[0]);
    }
    tail_call_game(kTextPrintAt, 0u, column, y, text);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E981A, hud_draw_banner_with_number, game::hud::draw_banner_with_time)
