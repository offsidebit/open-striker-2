// Arithmetic on times of day packed as BCD hhmmss (as the console's clock reports them).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kBcdToInt = 0x0C092FD6;  // math_bcd_to_int(bcd)
constexpr uint32_t kIntToBcd = 0x0C09300E;  // (value) -> packed BCD (still generated)

constexpr int32_t kHourWeight = 10000;      // hhmmss as a decimal number
constexpr int32_t kMinuteWeight = 100;
constexpr int32_t kOneDay = 240000;         // 24:00:00
constexpr int32_t kSecondsPerMinute = 60, kMinutesPerHour = 60, kHoursPerDay = 24;

// 32-bit wrapping product and sum, as mul.l / add compute them.
int32_t wrapping_mul(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
}
int32_t wrapping_add(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
}

}  // namespace

// Adds `hours` to the BCD time `time`, wrapping once past midnight. Both originals keep the
// caller's MACL (they save it around their multiplications), and so does SavedMacl here.
uint32_t bcd_time_add_hours(uint32_t time, int32_t hours) {
    uint32_t value;
    {
        SavedMacl macl;
        GuestFrame frame(12);  // pr, MACL and one local
        value = call_game<uint32_t>(kBcdToInt, time) + static_cast<uint32_t>(hours) * kHourWeight;
        if (static_cast<int32_t>(value) >= kOneDay) value -= kOneDay;
    }
    return tail_call_game<uint32_t>(kIntToBcd, value);
}

// Multiplies each field of the BCD time `time` by `factor`, carrying seconds into minutes and
// minutes into hours, and wraps the hours to a day.
uint32_t bcd_time_scale(uint32_t time, int32_t factor) {
    uint32_t value;
    {
        SavedMacl macl;
        GuestFrame frame(16);  // two saved registers, pr and MACL
        const int32_t decimal = call_game<int32_t>(kBcdToInt, time);
        int32_t hours = wrapping_mul(game_div(decimal, kHourWeight), factor);
        int32_t minutes = wrapping_mul(game_mod(game_div(decimal, kMinuteWeight), kMinuteWeight), factor);
        int32_t seconds = wrapping_mul(game_mod(decimal, kMinuteWeight), factor);
        minutes = wrapping_add(minutes, game_div(seconds, kSecondsPerMinute));
        seconds = game_mod(seconds, kSecondsPerMinute);
        hours = wrapping_add(hours, game_div(minutes, kMinutesPerHour));
        minutes = game_mod(minutes, kMinutesPerHour);
        hours = game_mod(hours, kHoursPerDay);
        value = static_cast<uint32_t>(wrapping_add(wrapping_add(wrapping_mul(hours, kHourWeight),
                                                                wrapping_mul(minutes, kMinuteWeight)),
                                                   seconds));
    }
    return tail_call_game<uint32_t>(kIntToBcd, value);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C093042, bcd_time_add_hours, game::engine::bcd_time_add_hours)
VS2_GAME_FUNCTION(0x0C093090, bcd_time_scale, game::engine::bcd_time_scale)
