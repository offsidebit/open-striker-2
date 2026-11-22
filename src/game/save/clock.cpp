// Real-time clock helpers: raw reads, the periodic update, conversions between seconds, date records and the
// memory card's BCD dates, and the moon's age.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "rc_runtime.h"

namespace vs2::game::save {
namespace {

// A decoded date record: signed halfword year, signed byte month and day.
class DateRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t year() const { return load<int16_t>(at(0)); }
    int32_t month() const { return load<int8_t>(at(2)); }
    int32_t day() const { return load<int8_t>(at(3)); }
};

constexpr uint32_t kRtcFlags = 0x0C1AB6B4;       // bit 0: read the clock hardware directly, bit 1: use consensus read
constexpr uint32_t kRtcLastSeconds = 0x0C1AB6B0; // word: last clock value in seconds
constexpr uint32_t kRtcReadRaw = 0x0C023BB4;     // writes one raw clock value to the address in the first argument
constexpr uint32_t kRtcReadStable = 0x0C023AD0;
constexpr uint32_t kRtcReadConsensus = 0x0C023B48;
constexpr uint32_t kSecondsToDate = 0x0C023990;  // (seconds, output date record)
constexpr uint32_t kWeekdayFormula = 0x0C023C08; // (year, month, day): 0..6
constexpr uint32_t kMoonAgeDays = 0x0C023C44;    // (date record): the moon's age in days, stored at +8
constexpr uint32_t kDateOffsetWeekday = 7;
constexpr uint32_t kDateOffsetMoonAge = 8;

constexpr uint32_t kDecodeOutputYear = 0;        // halfword
constexpr uint32_t kWeekdayTable = 0x0C12A648;   // 8 bytes, indexed by the low 3 bits of the last input byte
constexpr uint32_t kDaysPerMonthTerm = 13;
constexpr int kReadAttempts = 2;

// The clock hardware: a seconds counter split into two 16-bit registers.
constexpr uint32_t kRtcCounterHigh = 0xA0710000;
constexpr uint32_t kRtcCounterLow = 0xA0710004;

// Date records as seconds: the clock counts from 1950-01-01 00:00:00.
constexpr uint32_t kDateToSeconds = 0x0C0238FC;  // (date record, output word)
constexpr uint32_t kDaysBeforeMonth = 0x0C129AF8; // 12 words: 0, 31, 59, ... days of a common year before each month
constexpr uint32_t kDaysBeforeMonthBytes = 48;
constexpr uint32_t kEpochYear = 1950;
constexpr uint32_t kDaysPerYear = 365;
constexpr uint32_t kFirstLeapYearOffset = 2;     // 1952 is the first leap year after the epoch
constexpr int32_t kFebruary = 2;
constexpr uint32_t kMinutesPerHour = 60, kSecondsPerMinute = 60;

// The date record's fields read unsigned (zero-extended), as the conversions to seconds and to BCD read them;
// DateRecord above is the signed reading of the weekday computation.
class ClockDate : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t year() const { return load<uint16_t>(at(0)); }
    uint32_t month() const { return load<uint8_t>(at(2)); }    // 1..12
    uint32_t day() const { return load<uint8_t>(at(3)); }      // 1..31
    uint32_t hour() const { return load<uint8_t>(at(4)); }
    uint32_t minute() const { return load<uint8_t>(at(5)); }
    uint32_t second() const { return load<uint8_t>(at(6)); }
    uint32_t weekday() const { return load<uint8_t>(at(7)); }
};

// Moon phase: a new moon at 1999-04-15 05:34:09 and the mean synodic month, both in seconds.
constexpr uint32_t kReferenceNewMoon = 0x5CB417D1;
constexpr uint32_t kSynodicMonth = 0x0026EE7F;   // 2 551 423 s, 29.53 days
constexpr uint32_t kSecondsPerDay = 86400;

// BCD date records, as the memory card stores them.
constexpr uint32_t kCenturyDivisor = 100;
constexpr uint32_t kBcdWeekdayTable = 0x0C12A640; // 8 signed bytes: the card's weekday code for each clock weekday
constexpr uint32_t kWeekdayMask = 7;

}  // namespace

// rtc_bcd_to_dec: a packed BCD byte (as the clock stores it) to a plain number, tens * 10 + units.
uint32_t bcd_to_decimal(uint32_t bcd) { return (bcd >> 4) * 10 + (bcd & 15); }

// Reads the clock twice; if both raw values agree returns the first,
// otherwise returns `fallback`. (A read that reports failure is replaced by
// the fallback too.)
uint32_t rtc_read_stable(uint32_t fallback) {
    GuestFrame frame(44);  // saved r8..r14 and pr, and 12 bytes of locals (the pointer at +0, the two samples)
    const uint32_t buffer = frame[4];
    store<uint32_t>(frame[0], buffer);
    for (int i = 0; i < kReadAttempts; ++i) {
        const uint32_t slot = buffer + 4 * static_cast<uint32_t>(i);
        if (call_game<uint32_t>(kRtcReadRaw, slot) != 0) store<uint32_t>(slot, fallback);
    }
    if (load<uint32_t>(buffer) != load<uint32_t>(buffer + 4)) return fallback;
    return load<uint32_t>(buffer);
}

// Periodic clock update: bit 0 of the flags refreshes the last value with a
// stable read, bit 1 replaces it with a consensus read.
void rtc_tick() {
    GuestFrame frame(4);  // pr
    if ((load<uint32_t>(kRtcFlags) & 1) == 0) {
        const uint32_t value = call_game<uint32_t>(kRtcReadStable, load<uint32_t>(kRtcLastSeconds));
        store<uint32_t>(kRtcLastSeconds, value);
    }
    if ((load<uint32_t>(kRtcFlags) & 2) != 0) {
        const uint32_t value = call_game<uint32_t>(kRtcReadConsensus, 0u);
        store<uint32_t>(kRtcLastSeconds, value);
    }
}

// Calendar formula on (year, month, day): January and February count as
// months 13/14 of the previous year, then
// ((13 * month + 8) / 5 + year / 4 + year + day - 15) mod 7.
// (The shape of a day-of-week computation; the offset convention is the game's.)
uint32_t rtc_weekday_formula(uint32_t year, uint32_t month, uint32_t day) {
    if (static_cast<int32_t>(month & 0xFF) <= 2) {
        month += 12;
        year -= 1;
    }
    const int32_t month_term = static_cast<int32_t>(multiply_u16(month & 0xFF, kDaysPerMonthTerm) + 8);   // mulu.w: MACL
    const int32_t quotient = game_div(month_term, 5);
    const uint32_t y = year & 0xFFFF;
    const int32_t sum = static_cast<int32_t>((y >> 2) + static_cast<uint32_t>(quotient) + y + (day & 0xFF)) - 15;
    return static_cast<uint32_t>(game_mod(sum, 7));
}

// Fills a date record from the clock: the seconds value is the live clock
// (flag bit 0) or the last stored one, converted to year/month/day/...;
// then the weekday byte (+7) and the moon's age in days (+8) are computed from it.
// Returns the flags word.
uint32_t rtc_get_datetime(uint32_t date) {
    GuestFrame frame(12);  // saved r13, r14 and pr
    if ((load<uint32_t>(kRtcFlags) & 1) == 1) {
        const uint32_t seconds = call_game<uint32_t>(kRtcReadConsensus, 0u);
        call_game<void>(kSecondsToDate, seconds, date);
        store<uint32_t>(kRtcLastSeconds, seconds);
    } else {
        call_game<void>(kSecondsToDate, load<uint32_t>(kRtcLastSeconds), date);
    }
    const DateRecord decoded(date);
    const uint32_t year = static_cast<uint32_t>(decoded.year());
    const uint32_t month = static_cast<uint32_t>(decoded.month());
    const uint32_t day = static_cast<uint32_t>(decoded.day());
    store<uint8_t>(date + kDateOffsetWeekday, static_cast<uint8_t>(rtc_weekday_formula(year, month, day)));
    store<uint8_t>(date + kDateOffsetMoonAge, static_cast<uint8_t>(call_game<uint32_t>(kMoonAgeDays, date)));
    return load<uint32_t>(kRtcFlags);
}

// Decodes an 8-byte BCD date record `input` into `output`: a halfword year
// (century byte * 100 + year byte), five decoded bytes at +2..+6 and a
// mapped weekday byte at +7 (table lookup by the low 3 bits of input[7]).
void rtc_decode_date(uint32_t output, uint32_t input) {
    const uint32_t century = bcd_to_decimal(load<uint8_t>(input));
    // mulu.w: only the low 16 bits of the decoded century take part, and the product stays in MACL
    uint32_t year = multiply_u16(century, 100);
    year += bcd_to_decimal(load<uint8_t>(input + 1));
    store<uint16_t>(output + kDecodeOutputYear, static_cast<uint16_t>(year));
    for (uint32_t i = 2; i <= 6; ++i) {
        store<uint8_t>(output + i, static_cast<uint8_t>(bcd_to_decimal(load<uint8_t>(input + i))));
    }
    store<uint8_t>(output + 7, load<uint8_t>(kWeekdayTable + (load<uint8_t>(input + 7) & 7)));
}

// Reads the clock counter: the high half from the first register, the low half from the second. Always 0.
int32_t rtc_read_raw(uint32_t seconds_out) {
    const uint32_t high = load<uint32_t>(kRtcCounterHigh);
    const uint32_t low = load<uint32_t>(kRtcCounterLow);
    store<uint32_t>(seconds_out, (high << 16) | (low & 0xFFFF));
    return 0;
}

// Seconds since the clock's epoch of a date record, stored to `seconds_out`. Leap years are every fourth year from
// 1952 (no century rule). The month table is indexed in a stack copy, as the game's struct assignment made it; the
// word above the copy is the saved return address.
void rtc_date_to_seconds(uint32_t date_address, uint32_t seconds_out) {
    const ClockDate date(date_address);
    GuestFrame frame(4 + kDaysBeforeMonthBytes);
    copy_struct_words(frame[0], kDaysBeforeMonth, kDaysBeforeMonthBytes);
    store<uint32_t>(frame[kDaysBeforeMonthBytes], g_cpu.pr);

    const uint32_t years = date.year() - kEpochYear;
    const uint32_t yearsSinceLeap = years + kFirstLeapYearOffset;
    uint32_t days = (yearsSinceLeap >> 2) + multiply_32(years, kDaysPerYear);
    // The quotient above counts this year's leap day too; it only exists from March on.
    if ((yearsSinceLeap & 3) == 0 && static_cast<int32_t>(date.month()) <= kFebruary) days -= 1;
    days += load<uint32_t>(frame[0] + ((date.month() - 1) << 2));
    days += date.day() - 1;

    const uint32_t hours = days * 24 + date.hour();
    const uint32_t minutes = multiply_32(hours, kMinutesPerHour) + date.minute();
    const uint32_t seconds = multiply_32(minutes, kSecondsPerMinute) + date.second();
    store<uint32_t>(seconds_out, seconds);
}

// Starts the clock service: takes a confirmed reading as the last clock value, clears the read flags, runs one tick
// and registers the tick as a callback of interrupt event 0x900 with priority 92 (its handle is kept at 0C1AB6B8).
// Returns 0.
int32_t rtc_init() {
    constexpr uint32_t kTickHandle = 0x0C1AB6B8;
    constexpr uint32_t kRtcTick = 0x0C0237DC;
    constexpr uint32_t kEnableIrqSource = 0x0C0222D0;   // irq_enable_source(event, function, priority, argument)
    constexpr int16_t kTickEvent = 0x900;
    constexpr uint32_t kTickPriority = 92;
    GuestFrame frame(4);   // return address
    store<uint32_t>(kRtcLastSeconds, call_game<uint32_t>(kRtcReadConsensus));
    store<uint32_t>(kRtcFlags, 0);
    call_game(kRtcTick);
    store<uint32_t>(kTickHandle, call_game<uint32_t>(kEnableIrqSource, kTickEvent, kRtcTick, kTickPriority, 0u));
    return 0;
}

// Converts a clock value in seconds since 1950-01-01 into the date record: year, month, day, hour, minute, second,
// weekday (+7) and the moon's age (+8). The year comes from whole 365-day years less one day per elapsed leap
// year (every fourth year from 1952), stepping back a year when that runs past the year's start. The month search
// in a leap year compares the day with the table plus one from March on, and a leap-year day after February is
// then taken back by one - the original's own way of placing February 29th.
void rtc_seconds_to_date(uint32_t seconds, uint32_t date_address) {
    constexpr uint32_t kDaysBeforeMonthTable = 0x0C129B28;   // the same 12 words as kDaysBeforeMonth, copied
    constexpr uint32_t kSecondsPerMinuteU = 60, kMinutesPerHourU = 60, kHoursPerDay = 24, kMonths = 12;
    constexpr uint32_t kYear = 0, kMonth = 2, kDay = 3, kHour = 4, kMinute = 5, kSecond = 6;
    GuestFrame frame(4 + 4 + kDaysBeforeMonthBytes);   // r14, return address and the table copy
    const uint32_t daysBefore = frame[0];
    copy_struct_words(daysBefore, kDaysBeforeMonthTable, kDaysBeforeMonthBytes);
    const auto days_before = [daysBefore](uint32_t month) { return load<uint32_t>(daysBefore + 4 * month); };
    const auto leap_year = [date_address] { return game_mod(load<uint16_t>(date_address + kYear), 4) == 0; };

    // The divisions are made in this order with the runtime's division ladders (they leave the status bits).
    store<uint8_t>(date_address + kSecond, static_cast<uint8_t>(game_umod(seconds, kSecondsPerMinuteU)));
    uint32_t value = game_udiv(seconds, kSecondsPerMinuteU);
    store<uint8_t>(date_address + kMinute, static_cast<uint8_t>(game_umod(value, kMinutesPerHourU)));
    value = game_udiv(value, kMinutesPerHourU);
    store<uint8_t>(date_address + kHour, static_cast<uint8_t>(game_umod(value, kHoursPerDay)));
    const uint32_t days = game_udiv(value, kHoursPerDay);
    const uint32_t years = game_udiv(days, kDaysPerYear);
    uint32_t dayOfYear = game_umod(days, kDaysPerYear);

    const uint32_t leapDays = (years + 1) >> 2;
    if (leapDays > dayOfYear) {
        dayOfYear += kDaysPerYear - leapDays;
        store<uint16_t>(date_address + kYear, static_cast<uint16_t>(years + kEpochYear - 1));
        if (leap_year()) ++dayOfYear;
    } else {
        dayOfYear -= leapDays;
        store<uint16_t>(date_address + kYear, static_cast<uint16_t>(years + kEpochYear));
    }

    uint32_t month = 1;
    if (leap_year()) {
        if (dayOfYear >= days_before(1)) {
            for (month = 2; month < kMonths; ++month) {
                if (dayOfYear < days_before(month) + 1) break;
            }
        }
    } else {
        for (; month < kMonths; ++month) {
            if (dayOfYear < days_before(month)) break;
        }
    }
    store<uint8_t>(date_address + kMonth, static_cast<uint8_t>(month));
    store<uint8_t>(date_address + kDay, static_cast<uint8_t>(dayOfYear - days_before(month - 1) + 1));
    if (leap_year() && load<uint8_t>(date_address + kMonth) > static_cast<uint32_t>(kFebruary)) {
        store<int8_t>(date_address + kDay, static_cast<int8_t>(load<int8_t>(date_address + kDay) - 1));
    }

    const int16_t year = load<int16_t>(date_address + kYear);
    const int8_t month8 = load<int8_t>(date_address + kMonth), day8 = load<int8_t>(date_address + kDay);
    const uint32_t weekday = call_game<uint32_t>(kWeekdayFormula, year, month8, day8);
    store<uint8_t>(date_address + kDateOffsetWeekday, static_cast<uint8_t>(weekday));
    const uint32_t moonAge = call_game<uint32_t>(kMoonAgeDays, date_address);
    store<uint8_t>(date_address + kDateOffsetMoonAge, static_cast<uint8_t>(moonAge));
}

// The moon's age in whole days (0..29) on a date: the time since the reference new moon, folded into one synodic
// month (counted backwards for dates before it).
uint32_t rtc_moon_age_days(uint32_t date) {
    GuestFrame frame(8);  // return address and the seconds word
    call_game<void>(kDateToSeconds, date, frame[0]);
    const uint32_t seconds = load<uint32_t>(frame[0]);
    uint32_t age;
    if (seconds >= kReferenceNewMoon) {
        age = game_umod(seconds - kReferenceNewMoon, kSynodicMonth);
    } else {
        age = kSynodicMonth - game_umod(kReferenceNewMoon - seconds, kSynodicMonth);
    }
    return game_udiv(age, kSecondsPerDay);
}

// A number 0..99 as one packed BCD byte: tens in the high nibble, units in the low one.
uint32_t rtc_to_bcd(uint32_t value) {
    const uint32_t tens = game_udiv(value, 10);
    const uint32_t units = game_umod(value, 10);
    return (tens << 4) + units;
}

// Encodes a date record as the memory card's 8-byte BCD date: century, year, month, day, hour, minute, second,
// then the card's weekday code. The year halfword is read once for each of its two bytes.
void rtc_read_date_bcd(uint32_t output, uint32_t date_address) {
    const ClockDate date(date_address);
    store<uint8_t>(output, static_cast<uint8_t>(rtc_to_bcd(game_div(date.year(), kCenturyDivisor))));
    store<uint8_t>(output + 1, static_cast<uint8_t>(rtc_to_bcd(game_mod(date.year(), kCenturyDivisor))));
    store<uint8_t>(output + 2, static_cast<uint8_t>(rtc_to_bcd(date.month())));
    store<uint8_t>(output + 3, static_cast<uint8_t>(rtc_to_bcd(date.day())));
    store<uint8_t>(output + 4, static_cast<uint8_t>(rtc_to_bcd(date.hour())));
    store<uint8_t>(output + 5, static_cast<uint8_t>(rtc_to_bcd(date.minute())));
    store<uint8_t>(output + 6, static_cast<uint8_t>(rtc_to_bcd(date.second())));
    store<int8_t>(output + 7, load<int8_t>(kBcdWeekdayTable + (date.weekday() & kWeekdayMask)));
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C023AD0, rtc_read_stable, game::save::rtc_read_stable)
VS2_GAME_FUNCTION(0x0C0237DC, rtc_tick_isr, game::save::rtc_tick)
VS2_GAME_FUNCTION(0x0C023C08, rtc_weekday_formula, game::save::rtc_weekday_formula)
VS2_GAME_FUNCTION(0x0C0237A4, rtc_init, game::save::rtc_init)
VS2_GAME_FUNCTION(0x0C023990, rtc_seconds_to_date, game::save::rtc_seconds_to_date)
VS2_GAME_FUNCTION(0x0C023806, rtc_get_datetime, game::save::rtc_get_datetime)
VS2_GAME_FUNCTION(0x0C036522, rtc_decode_year, game::save::rtc_decode_date)
VS2_GAME_FUNCTION(0x0C036484, rtc_bcd_to_dec, game::save::bcd_to_decimal)
VS2_GAME_FUNCTION(0x0C023BB4, rtc_read_raw, game::save::rtc_read_raw)
VS2_GAME_FUNCTION(0x0C0238FC, rtc_date_to_seconds, game::save::rtc_date_to_seconds)
VS2_GAME_FUNCTION(0x0C023C44, rtc_moon_age_days, game::save::rtc_moon_age_days)
VS2_GAME_FUNCTION(0x0C036460, rtc_to_bcd, game::save::rtc_to_bcd)
VS2_GAME_FUNCTION(0x0C03649C, rtc_read_date_bcd, game::save::rtc_read_date_bcd)
