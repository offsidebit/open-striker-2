// The floating-point conversion of the Katana SDK's printf core (libsh4nlfzn): %f, %e/%E and %g/%G.
//
// The core (0C042BD8) calls it with the address of its va_list word, the output buffer, the conversion character
// and its conversion record. The record describes the field: +0 flag byte (0x04 '#', 0x08 '+', 0x10 ' ', 0x20
// set here for %g: drop trailing zeros), +1 the padding character, +4 the width, +8 the precision (-1 = none),
// and, written here, where the core inserts zeros and padding around the text: +16 where leading zeros go, +28
// how many, +20/+32 and +24/+36 two places and counts of zeros inside the number, +40 the spaces of padding.
//
// The argument is read as a single float and widened to double in double-precision mode (FPSCR.PR = 1); the
// decimal digits come from math_format_decimal_core and its. The runtime only models single precision: setting
// PR stops the program there (rc_fpu_pr_unsupported), exactly where the generated original stops, so nothing past
// the first mode switch runs today. The rest mirrors the SH-4 code as the hardware runs it (the double compare
// with zero included), so it stays right if double precision is ever supported. FPSCR.SZ is 0 on entry (the
// compiler's convention; the caller restores PR alone afterwards).
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kFormatDecimal = 0x0C0443EC;   // math_format_decimal_core(digits, packed, &exponent, &sign) on dr4
constexpr uint32_t kUnpackDigits = 0x0C0442BC;    // its(packed, text, digits)
constexpr uint32_t kStringLength = 0x0C0442AC;    // math_zero_return: strlen(text)
constexpr uint32_t kRoundDigits = 0x0C044242;     // math_scaled_step(digits, index): rounds the digit text at index
constexpr uint32_t kZeroDouble = 0x0C043D28;      // literal word 0, loaded into both halves of dr2

constexpr uint32_t kSignificantDigits = 17;
constexpr int32_t kDefaultPrecision = 6;
constexpr uint32_t kSingleModeMask = 0xFFE7FFFF;   // clears FPSCR.PR and FPSCR.SZ before each call

// Conversion record.
constexpr uint32_t kFlags = 0, kPadChar = 1, kWidth = 4, kPrecision = 8;
constexpr uint32_t kLeadZerosAt = 16, kZerosAAt = 20, kZerosBAt = 24, kLeadZeros = 28, kZerosA = 32, kZerosB = 36,
                   kPadding = 40;
constexpr int32_t kAlternate = 0x04, kSignFlags = 0x18, kPlus = 0x08, kSpace = 0x10, kGeneral = 0x20;

// Frame locals (offsets from the stack pointer after the original's `add #-64`).
constexpr uint32_t kFrameBytes = 96;   // r8..r14, pr and 64 bytes of locals
constexpr uint32_t kExponent = 0, kSignEnd = 4, kConversion = 8, kDigitsPointer = 12, kTextPointer = 16;
constexpr uint32_t kSignByte = 20, kDigits = 24, kPacked = 56;

int8_t byte_at(uint32_t address) { return load<int8_t>(address); }
int32_t field(uint32_t spec, uint32_t offset) { return load<int32_t>(spec + offset); }
void set_field(uint32_t spec, uint32_t offset, int32_t value) { store<int32_t>(spec + offset, value); }
void set_field(uint32_t spec, uint32_t offset, uint32_t value) { store<uint32_t>(spec + offset, value); }

void set_double_precision() { set_fpscr(&g_cpu, g_cpu.fpscr | FPSCR_PR); }
void set_single_precision() { set_fpscr(&g_cpu, g_cpu.fpscr & kSingleModeMask); }

// The fraction keeps its trailing zeros (and records them) unless %g without '#'. The original tests 0x20 twice in
// a row; the second test can never decide.
bool keeps_trailing_zeros(int32_t flags) { return (flags & kGeneral) == 0 || (flags & kAlternate) != 0; }

// Drops the zeros at the end of the text, one character of `length` each.
void strip_trailing_zeros(uint32_t& cursor, int32_t& length) {
    while (byte_at(cursor - 1) == '0') {
        --length;
        --cursor;
    }
}

// The padding of a field of `length` characters starting at `start`: zeros after a sign when the padding character
// is '0', spaces otherwise.
void set_padding(uint32_t spec, uint32_t start, uint32_t signEnd, int32_t length) {
    const int8_t first = byte_at(start);
    if ((first == '+' || first == '-' || first == ' ') && field(spec, kWidth) > length &&
        byte_at(spec + kPadChar) == '0') {
        set_field(spec, kLeadZerosAt, signEnd);
        set_field(spec, kLeadZeros, field(spec, kWidth) - length);
        set_field(spec, kPadding, 0);
    } else if (field(spec, kWidth) > length) {
        set_field(spec, kPadding, field(spec, kWidth) - length);
    } else {
        set_field(spec, kPadding, 0);
    }
}

// Zeros recorded at the start of the text go after the leading zeros.
void move_zeros_after_lead(uint32_t spec, uint32_t start) {
    if (load<uint32_t>(spec + kZerosAAt) == start) set_field(spec, kZerosAAt, load<uint32_t>(spec + kLeadZerosAt));
}

}  // namespace

// math_divmod_scaled_core: converts the next variadic argument for the conversion `conversion` ('f', 'e', 'E', 'g',
// 'G') into `out`, NUL-terminated, and fills the layout fields of `spec`. An infinity or NaN writes an empty string,
// the field width, and '+', '-' or '*' in the padding byte.
void printf_convert_float(uint32_t argumentPointer, uint32_t out, int32_t conversion, uint32_t spec) {
    GuestFrame frame(kFrameBytes);
    store<int32_t>(frame[kConversion], conversion);

    // va_arg: the word after the current one, kept 4-byte aligned.
    const uint32_t current = load<uint32_t>(argumentPointer);
    store<uint32_t>(frame[kDigitsPointer], current + 4);
    const uint32_t next = ((current + 4) & 3) == 0 ? load<uint32_t>(frame[kDigitsPointer]) : current + 8;
    store<uint32_t>(argumentPointer, next);
    store<uint32_t>(frame[kSignEnd], next - 4);
    const uint32_t argument = ((next - 4) & 3) == 0 ? load<uint32_t>(frame[kSignEnd]) : next - 8;

    // fr3 = the float, widened into dr2 and copied to dr4 (the argument of math_format_decimal_core).
    const uint32_t entryMode = g_cpu.fpscr;
    g_cpu.fr.u[3] = load<uint32_t>(argument);
    const int32_t precision = field(spec, kPrecision);
    g_cpu.fpul = g_cpu.fr.u[3];
    set_fpscr(&g_cpu, entryMode | FPSCR_PR);
    float single;
    std::memcpy(&single, &g_cpu.fpul, sizeof single);
    set_dr(&g_cpu, 2, static_cast<double>(single));
    g_cpu.fr.u[4] = g_cpu.fr.u[2];
    g_cpu.fr.u[5] = g_cpu.fr.u[3];
    if (precision == -1) set_field(spec, kPrecision, kDefaultPrecision);

    const uint32_t digits = frame[kDigits];   // digits[0] receives a carry out of rounding
    store<uint32_t>(frame[kDigitsPointer], digits);
    store<uint8_t>(digits, '0');
    const uint32_t start = out;
    uint32_t cursor = out;
    g_cpu.fr.u[2] = load<uint32_t>(kZeroDouble);
    g_cpu.fr.u[3] = g_cpu.fr.u[2];
    set_double_precision();
    if (get_dr(&g_cpu, 4) == get_dr(&g_cpu, 2)) {
        store<uint8_t>(frame[kSignByte], 1);
        store<uint8_t>(digits + 1, 0);
    } else {
        set_single_precision();
        const int32_t special = call_game<int32_t>(kFormatDecimal, kSignificantDigits, frame[kPacked],
                                                   frame[kExponent], frame[kSignByte]);
        if (special != 0) {
            store<uint8_t>(cursor, 0);
            if (field(spec, kPrecision) > field(spec, kWidth))
                set_field(spec, kPadding, field(spec, kPrecision));
            else
                set_field(spec, kPadding, field(spec, kWidth));
            const uint8_t mark = special == 1 ? '+' : special == -1 ? '-' : '*';
            store<uint8_t>(spec + kPadChar, mark);
            return;
        }
        set_single_precision();
        call_game(kUnpackDigits, frame[kPacked], digits + 1, kSignificantDigits);
    }

    // Drop the leading zeros of the digit text (each one moves the exponent).
    int32_t count = 1;   // r10: first significant digit, then the number of digits
    while (byte_at(digits + count) == '0') ++count;
    if (count > 1) {
        set_single_precision();
        const int32_t rest = call_game<int32_t>(kStringLength, digits + count);
        store<int32_t>(frame[kExponent], load<int32_t>(frame[kExponent]) + (count - 1));
        int32_t to = 1;
        if (!(to > rest)) {
            do {
                store<int8_t>(digits + to, byte_at(digits + count));
                ++to;
                ++count;
            } while (!(to > rest));
        }
        store<uint8_t>(digits + to, 0);
    }
    set_single_precision();
    const uint32_t text = digits + 1;
    store<uint32_t>(frame[kTextPointer], text);
    count = call_game<int32_t>(kStringLength, text);

    // Reverse the digit text in place.
    const int32_t half = (count + (count < 0 ? 1 : 0)) >> 1;
    store<int32_t>(frame[kSignEnd], half);
    if (half > 0) {
        uint32_t low = text, high = text + count - 1;
        int32_t swapped = 0;
        do {
            const int8_t a = byte_at(low);
            store<int8_t>(low, byte_at(high));
            store<int8_t>(high, a);
            --high;
            ++swapped;
            ++low;
        } while (swapped < half);
    }
    int32_t exponent = load<int32_t>(frame[kExponent]);
    if (count == 0) {
        store<uint8_t>(text, '0');
        count = 1;
        exponent = 0;
    }

    // %g picks %e or %f from the decimal exponent.
    if (conversion == 'g' || conversion == 'G') {
        store<int8_t>(spec + kFlags, static_cast<int8_t>(byte_at(spec + kFlags) | kGeneral));
        const int32_t decimalExponent = exponent + count - 1;
        if (decimalExponent < -4 || decimalExponent > field(spec, kPrecision))
            conversion -= 2;
        else
            conversion = 'f';
    }

    if (byte_at(frame[kSignByte]) == 1) {
        const int32_t sign = byte_at(spec + kFlags) & kSignFlags;
        if (sign == kPlus) {
            store<uint8_t>(cursor++, '+');
        } else if (sign == kSpace) {
            store<uint8_t>(cursor++, ' ');
        }
    } else {
        store<uint8_t>(cursor++, '-');
    }
    const uint32_t signEnd = start + 1;
    int32_t length = 0;   // r4: characters of the field

    if (conversion == 'f' && exponent >= 0) {
        // The integer part is all the digits; the fraction is only zeros.
        for (int32_t i = 0; i < count; ++i) store<int8_t>(cursor++, byte_at(text + i));
        set_field(spec, kZerosAAt, cursor);
        set_field(spec, kZerosA, exponent);
        int32_t flags = byte_at(spec + kFlags);
        if (((flags & kGeneral) == 0 && field(spec, kPrecision) > 0) || (flags & kAlternate) != 0) {
            store<uint8_t>(cursor++, '.');
            ++length;
        }
        flags = byte_at(spec + kFlags);
        if (keeps_trailing_zeros(flags)) {
            set_field(spec, kZerosBAt, cursor);
            set_field(spec, kZerosB, field(spec, kPrecision));
            length += field(spec, kPrecision);
        }
        length += exponent;
        length += count;
        set_padding(spec, start, signEnd, length);
    } else if (conversion == 'f') {
        // Digits before and after the point; rounded to the precision first.
        exponent += count;
        const int32_t roundAt = exponent + field(spec, kPrecision);
        if (!(roundAt >= count) && roundAt >= 0) {
            set_single_precision();
            call_game(kRoundDigits, digits, roundAt + 1);
        }
        int32_t from, origin;   // r5: next digit to copy, r6: index of the first digit
        if (exponent > 0) {
            if (byte_at(digits) == '0') {
                from = 1;
                origin = 1;
            } else {   // rounding carried into digits[0]
                ++count;
                from = 0;
                origin = 0;
                ++exponent;
            }
            while (exponent > 0) {
                store<int8_t>(cursor, byte_at(digits + from));
                ++length;
                ++from;
                ++cursor;
                --exponent;
            }
            store<uint8_t>(cursor++, '.');
            for (;;) {
                const bool allCopied = from - origin >= count;
                ++length;
                if (allCopied || !(field(spec, kPrecision) > 0)) break;
                store<int8_t>(cursor, byte_at(digits + from));
                ++from;
                ++cursor;
                set_field(spec, kPrecision, field(spec, kPrecision) - 1);
            }
            int32_t flags = byte_at(spec + kFlags);
            if (keeps_trailing_zeros(flags)) {
                set_field(spec, kZerosAAt, cursor);
                length += field(spec, kPrecision);
                set_field(spec, kZerosA, field(spec, kPrecision));
            } else {
                strip_trailing_zeros(cursor, length);
            }
            flags = byte_at(spec + kFlags);
            if ((flags & kAlternate) == 0 && byte_at(cursor - 1) == '.') {
                if (field(spec, kZerosA) == 0 || (flags & kGeneral) != 0) {
                    const int32_t zeros = field(spec, kZerosA);
                    set_field(spec, kZerosA, 0);
                    --cursor;
                    set_field(spec, kZerosAAt, start);
                    length = length - zeros - 1;
                }
            }
        } else {
            // 0.000ddd: zeros after the point, then the digits.
            if (byte_at(digits) == '0') {
                from = 1;
                origin = 1;
            } else {
                ++count;
                from = 0;
                origin = 0;
                ++exponent;
            }
            if (exponent > 0) {
                from = 1;
                store<int8_t>(cursor, byte_at(digits));
            } else {
                store<uint8_t>(cursor, '0');
            }
            length = 1;
            ++cursor;
            store<uint8_t>(cursor, '.');
            ++length;
            ++cursor;
            if (!(exponent >= 0)) {
                set_field(spec, kZerosAAt, cursor);
                if (field(spec, kPrecision) > -exponent) {
                    set_field(spec, kZerosA, -exponent);
                    length -= exponent;
                } else {
                    set_field(spec, kZerosA, field(spec, kPrecision));
                    length += field(spec, kPrecision);
                }
                set_field(spec, kPrecision, field(spec, kPrecision) + exponent);
            }
            while (!(from - origin >= count) && field(spec, kPrecision) > 0) {
                store<int8_t>(cursor, byte_at(digits + from));
                ++length;
                ++from;
                ++cursor;
                set_field(spec, kPrecision, field(spec, kPrecision) - 1);
            }
            int32_t flags = byte_at(spec + kFlags);
            if (keeps_trailing_zeros(flags)) {
                if (field(spec, kPrecision) > 0) {
                    set_field(spec, kZerosBAt, cursor);
                    set_field(spec, kZerosB, field(spec, kPrecision));
                    length += field(spec, kPrecision);
                }
            } else {
                strip_trailing_zeros(cursor, length);
            }
            flags = byte_at(spec + kFlags);
            if ((flags & kAlternate) == 0 && byte_at(cursor - 1) == '.') {
                if ((field(spec, kZerosA) == 0 && field(spec, kZerosB) == 0) || (flags & kGeneral) != 0) {
                    const int32_t zerosA = field(spec, kZerosA), zerosB = field(spec, kZerosB);
                    --cursor;
                    set_field(spec, kZerosB, 0);
                    set_field(spec, kZerosA, 0);
                    length = length - zerosA - zerosB;
                    set_field(spec, kZerosAAt, start);
                    set_field(spec, kZerosBAt, 0);
                    --length;
                }
            }
        }
        set_padding(spec, start, signEnd, length);
        move_zeros_after_lead(spec, start);
    } else {
        // d.ddde+xx
        if (!(field(spec, kPrecision) + 1 >= count)) {
            set_single_precision();
            call_game(kRoundDigits, digits, field(spec, kPrecision) + 2);
        }
        int32_t origin;
        if (byte_at(digits) == '0') {
            origin = 1;
        } else {
            ++count;
            origin = 0;
            --exponent;
        }
        exponent += count - origin;
        int32_t from = origin + 1;
        store<int8_t>(cursor, byte_at(digits + origin));
        ++cursor;
        store<uint8_t>(cursor, '.');
        length = 2;
        ++cursor;
        while (!(from > count) && field(spec, kPrecision) > 0) {
            store<int8_t>(cursor, byte_at(digits + from));
            ++length;
            ++from;
            ++cursor;
            set_field(spec, kPrecision, field(spec, kPrecision) - 1);
        }
        int32_t flags = byte_at(spec + kFlags);
        if (keeps_trailing_zeros(flags)) {
            set_field(spec, kZerosAAt, cursor);
            set_field(spec, kZerosA, field(spec, kPrecision));
            length += field(spec, kPrecision);
        } else {
            strip_trailing_zeros(cursor, length);
        }
        flags = byte_at(spec + kFlags);
        if ((flags & kAlternate) == 0 && byte_at(cursor - 1) == '.') {
            if (field(spec, kZerosA) == 0 || (flags & kGeneral) != 0) {
                const int32_t zeros = field(spec, kZerosA);
                set_field(spec, kZerosAAt, start);
                --cursor;
                set_field(spec, kZerosA, 0);
                length = length - zeros - 1;
            }
        }
        store<uint8_t>(cursor++, conversion == 'e' ? 'e' : 'E');
        ++length;
        if (exponent >= 0) {
            store<uint8_t>(cursor++, '+');
        } else {
            store<uint8_t>(cursor++, '-');
            exponent = -exponent;
        }
        ++length;
        if (exponent >= 100) {
            cursor += 2;
            length += 3;
        } else {
            store<uint8_t>(cursor, '0');
            ++cursor;
            length += 2;
            store<uint8_t>(cursor, '0');
        }
        const uint32_t end = cursor + 1;
        while (exponent > 0) {   // digits written backwards from the last one
            store<uint8_t>(cursor, static_cast<uint8_t>(game_mod(exponent, 10) + '0'));
            --cursor;
            exponent = game_div(exponent, 10);
        }
        cursor = end;
        set_padding(spec, start, signEnd, length);
        move_zeros_after_lead(spec, start);
    }
    store<uint8_t>(cursor, 0);
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C043B44, math_divmod_scaled_core, game::libc::printf_convert_float)
