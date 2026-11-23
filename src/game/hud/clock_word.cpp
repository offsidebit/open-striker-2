// Real-time clock helpers: hud_read_clock_word packs four fields of the clock into one word of packed decimal digits;
// util_bcd_weekday gives the day of the week of a packed-decimal date.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kGetDateTime = 0x0C023806;      // rtc_get_datetime(buffer): fills a date/time record
constexpr uint32_t kDateTimeBuffer = 4;            // offset of the record in the function's frame
constexpr uint32_t kFields = 7;                    // frame offset of the record's four u8 fields (+3 of the record)
constexpr int32_t kBase = 10;

// One field as two packed decimal digits: tens in the high nibble, units in the low one, computed with
// the game's division and remainder.
uint32_t packed_digits(uint32_t field) {
    const int32_t value = static_cast<int32_t>(field);
    const uint32_t tens = static_cast<uint32_t>(game_div(value, kBase));
    return (tens << 4) + static_cast<uint32_t>(game_mod(value, kBase));
}

}  // namespace

// hud_read_clock_word @0C10CED4: reads the clock and stores a word at `out` whose bytes, from the most
// significant, are the packed digits of the clock record's four bytes at +3, +4, +5 and +6 (offsets
// from the start of the record; the first lies in the 0xFF000000 byte, the last in 0xFF).
void clock_word(uint32_t out) {
    GuestFrame frame(20);    // pr and the 16-byte frame: the output pointer and the clock record
    store<uint32_t>(frame[0], out);
    call_game(kGetDateTime, frame[kDateTimeBuffer]);
    uint32_t word = 0;
    constexpr uint32_t kMasks[4] = {0xFF000000u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu};
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t digits = packed_digits(load<uint8_t>(frame[kFields + i]));
        word |= (digits << (24 - 8 * i)) & kMasks[i];
    }
    store<uint32_t>(load<uint32_t>(frame[0]), word);
}

// util_bcd_weekday (0C10A0A8): the day of the week (0 = Sunday .. 6 = Saturday) of the date given as packed
// decimal bytes: a two-digit year (97..99 are 1997..1999, the rest 2000..2096), month and day. It is Zeller's
// congruence with January and February counted as months 13 and 14 of the previous year.
int32_t bcd_weekday(uint32_t yearDigits, uint32_t monthDigits, uint32_t dayDigits) {
    constexpr uint32_t kBcdToInt = 0x0C093CF2;   // util_bcd_to_int(packed digits)
    constexpr int32_t kFirstCenturyYear = 97;     // two-digit years from here on are 19xx
    constexpr int32_t kMarch = 3, kMonthsPerYear = 12, kDaysPerWeek = 7;
    int32_t year, month, day;
    {
        // Saved r11..r13, pr, MACL and three locals.
        GuestFrame frame(32);
        year = call_game<int32_t>(kBcdToInt, yearDigits & 0xFF);
        month = call_game<int32_t>(kBcdToInt, monthDigits & 0xFF);
        day = call_game<int32_t>(kBcdToInt, dayDigits & 0xFF);
    }
    year += year >= kFirstCenturyYear ? 1900 : 2000;
    if (month < kMarch) {
        month += kMonthsPerYear;
        year -= 1;
    }
    const int32_t monthTerm = game_div(13 * month + 8, 5);
    const int32_t sum = year / 4 + monthTerm - game_div(year, 100) + game_div(year, 400) + year + day;
    return game_mod(sum, kDaysPerWeek);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10CED4, hud_read_clock_word, game::hud::clock_word)
VS2_GAME_FUNCTION(0x0C10A0A8, util_bcd_weekday, game::hud::bcd_weekday)
