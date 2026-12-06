// Pieces of the C library's printf (libsh4nlfzn) used by its format core (math_divide_wide_core and
// math_divide_wide_full): the integer conversion, the length of a string, and the two output-sink helpers.
//
// A conversion specification record (`spec`): byte +0 the flags (4 '#', 8 '+', 16 ' '), byte +1 the padding
// character, word +4 the field width, word +8 the precision, word +20 where the digits start in the output (after a
// sign or a 0x prefix), word +32 the leading zeros to insert there, word +40 the padding to put before it all.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "runtime.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kSpecFlags = 0, kSpecPad = 1, kSpecWidth = 4, kSpecPrecision = 8;
constexpr uint32_t kSpecDigits = 20, kSpecZeros = 32, kSpecPadding = 40;
constexpr int32_t kFlagAlternate = 4, kFlagPlus = 8, kFlagSpace = 16;

bool is_sign(int32_t c) { return c == '+' || c == '-' || c == ' '; }

}  // namespace

// math_unsigned_divmod_helper: writes `value` for the conversion character `conversion` (d, i, u, o, x, X) to
// `out` as a NUL-terminated string - the sign or ' ' for d/i, a "0x"/"0X" prefix for '#' with x/X, then the digits -
// and fills the spec's words +20, +32 and +40 for the caller's padding. A value of 0 has no digits when the
// precision is 0. The digits are made in a 12-byte buffer in the frame (lowest first) with rt_unsigned_mod and
// rt_unsigned_div. For any other conversion character the base is whatever the caller left in r8 (the original
// never sets it then); a base below 8 would make more digits than the buffer holds, which in the original runs over
// its saved registers.
void format_integer(uint32_t value, uint32_t out, uint32_t conversion, uint32_t spec) {
    constexpr uint32_t kFrameBytes = 48;   // r14..r8, pr, then a word and the 12-byte digit buffer
    GuestFrame frame(kFrameBytes);
    const uint32_t digits = frame[4];
    store<uint8_t>(out, 0);
    const bool isSigned = conversion == 'd' || conversion == 'i';
    uint32_t base;
    if (isSigned || conversion == 'u')
        base = 10;
    else if (conversion == 'o')
        base = 8;
    else if (conversion == 'x' || conversion == 'X')
        base = 16;
    else
        base = g_cpu.r[8];
    uint32_t magnitude = isSigned && static_cast<int32_t>(value) < 0 ? 0 - value : value;

    uint32_t count = 0;    // digits in the buffer
    uint32_t length = 0;   // characters before the padding: prefix, sign and digits
    if (magnitude == 0) {
        if (load<uint32_t>(spec + kSpecPrecision) != 0) {
            store<uint8_t>(digits, '0');
            count = 1;
        }
    } else {
        for (;;) {
            const uint32_t at = digits + count;
            store<uint8_t>(at, static_cast<uint8_t>(game_umod(magnitude, base)));
            if (load<int8_t>(at) > 9) {
                if (conversion == 'x')
                    store<uint8_t>(at, static_cast<uint8_t>(load<int8_t>(at) + ('a' - 10)));
                else
                    store<uint8_t>(at, static_cast<uint8_t>(load<int8_t>(at) + ('A' - 10)));
            } else {
                store<uint8_t>(digits + count, static_cast<uint8_t>(load<int8_t>(digits + count) + '0'));
            }
            magnitude = game_udiv(magnitude, base);
            ++count;
            if (magnitude == 0) break;
            loop_back_edge(0x0C04338E);
        }
    }

    uint32_t cursor = out;
    if (load<int8_t>(spec + kSpecFlags) & kFlagAlternate) {
        if (conversion == 'o') {
            if (value != 0) store<uint8_t>(digits + count++, '0');
        } else if (conversion == 'x' || conversion == 'X') {
            if (value != 0) {
                store<uint8_t>(cursor++, '0');
                store<uint8_t>(cursor++, static_cast<uint8_t>(conversion));
                length = 2;
            }
        }
    }
    length += count;

    if (isSigned && (load<uint32_t>(spec + kSpecPrecision) != 0 || value != 0)) {
        if (static_cast<int32_t>(value) >= 0) {
            const int32_t flags = load<int8_t>(spec + kSpecFlags);
            if (flags & kFlagPlus) {
                ++length;
                store<uint8_t>(cursor++, '+');
            } else if (flags & kFlagSpace) {
                store<uint8_t>(cursor++, ' ');
                ++length;
            }
        } else {
            store<uint8_t>(cursor++, '-');
            ++length;
        }
    }

    if (is_sign(load<int8_t>(out))) {
        store<uint32_t>(spec + kSpecDigits, out + 1);
    } else if (load<int8_t>(spec + kSpecFlags) & kFlagAlternate) {
        if (conversion == 'X' || conversion == 'x')
            store<uint32_t>(spec + kSpecDigits, out + 2);
        else if (conversion == 'o')
            store<uint32_t>(spec + kSpecDigits, out + 1);
    } else {
        store<uint32_t>(spec + kSpecDigits, out);
    }

    int32_t total;   // the characters before padding, at least the precision
    if (load<int32_t>(spec + kSpecPrecision) > static_cast<int32_t>(length)) {
        total = load<int32_t>(spec + kSpecPrecision);
        store<uint32_t>(spec + kSpecZeros, static_cast<uint32_t>(total) - length);
    } else {
        store<uint32_t>(spec + kSpecZeros, 0);
        total = static_cast<int32_t>(length);
    }

    // The padding: with a sign and '0' as the padding character it becomes leading zeros instead.
    bool padded = false;
    if (is_sign(load<int8_t>(out))) {
        if (load<int32_t>(spec + kSpecWidth) > total) {
            if (load<int8_t>(spec + kSpecPad) == '0') {
                const uint32_t width = load<uint32_t>(spec + kSpecWidth);
                const uint32_t zeros = load<uint32_t>(spec + kSpecZeros);
                store<uint32_t>(spec + kSpecZeros, zeros + (width - static_cast<uint32_t>(total)));
                store<uint32_t>(spec + kSpecPadding, 0);
                padded = true;
            }
        } else {
            store<uint32_t>(spec + kSpecPadding, 0);
            padded = true;
        }
    }
    if (!padded) {
        if (load<int32_t>(spec + kSpecWidth) > total)
            store<uint32_t>(spec + kSpecPadding, load<uint32_t>(spec + kSpecWidth) - static_cast<uint32_t>(total));
        else
            store<uint32_t>(spec + kSpecPadding, 0);
    }

    for (int32_t i = static_cast<int32_t>(count) - 1; i >= 0;) {
        const uint8_t digit = load<uint8_t>(digits + static_cast<uint32_t>(i));
        --i;
        store<uint8_t>(cursor++, digit);
        if (i >= 0) loop_back_edge(0x0C0434FE);
    }
    store<uint8_t>(cursor, 0);
}

// math_zero_return: the length of the NUL-terminated string at `text` (strlen).
uint32_t string_length(uint32_t text) {
    uint32_t length = 0;
    while (load<int8_t>(text++) != 0) {
        loop_back_edge(0x0C0442B0);
        ++length;
    }
    return length;
}

// math_store_byte_field: for a string sink (kind word +0 == 1), terminates the string at its write pointer (+4).
void sink_terminate(uint32_t sink) {
    constexpr uint32_t kStringSink = 1, kWritePointer = 4;
    if (load<uint32_t>(sink) == kStringSink) store<uint8_t>(load<uint32_t>(sink + kWritePointer), 0);
}

// math_load_byte_field: 0 for a string sink, else the error bit (0x40) of the stream's flag byte +16 (the stream
// record's address is at +4).
uint32_t sink_error(uint32_t sink) {
    constexpr uint32_t kStringSink = 1, kStream = 4, kStreamFlags = 16, kErrorBit = 0x40;
    if (load<uint32_t>(sink) == kStringSink) return 0;
    return static_cast<uint32_t>(load<int8_t>(load<uint32_t>(sink + kStream) + kStreamFlags)) & kErrorBit;
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C043318, math_unsigned_divmod_helper, game::libc::format_integer)
VS2_GAME_FUNCTION(0x0C0442AC, math_zero_return, game::libc::string_length)
VS2_GAME_FUNCTION(0x0C04357A, math_store_byte_field, game::libc::sink_terminate)
VS2_GAME_FUNCTION(0x0C04358A, math_load_byte_field, game::libc::sink_error)
