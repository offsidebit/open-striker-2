// The formatting core of the C library's printf family (libsh4nlfzn), 0C042BD8 (math_divide_wide_core before it was
// identified): `format` is written to an output stream, its conversions taking their arguments from a va_list.
//
// The va_list is the core's fifth argument, passed on the stack; the core steps it in place, in its caller's stack
// slot (the float converter 0C043B44 is handed the slot's address and steps it there too). An argument is a word
// taken at the next 4-byte boundary after the list pointer, the library's va_arg for every type it reads.
//
// The output stream is a 16-byte record built in the core's frame: the mode (1: into the memory at +4, advanced as
// it is written; otherwise one character at a time through the callback at +12, called (character, +4)), the
// target at +4 and the number of characters written at +8 (the result). The record of the conversion being
// formatted (44 bytes, see ConversionSpec) is in the frame too; the integer and float converters fill it in.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kErrorWord = 0x0C1BEFC4;    // the C library's error word
constexpr uint32_t kCharClasses = 0x0C12AB68;  // ctype table: one byte per character, bit 2 = decimal digit
constexpr uint8_t kDigitClass = 0x04;

constexpr int32_t kErrorNoStream = 1106;      // mode 0 with no stream
constexpr int32_t kErrorNotOpen = 1300;       // the stream's flags (+16) have none of bits 0..2
constexpr int32_t kErrorReadOnly = 1302;      // bit 0 set without bit 2
constexpr int32_t kErrorBadFormat = 1304;     // bad conversion, or a width/precision above 512

constexpr uint32_t kEmit = 0x0C043522;            // math_copy_result_words: emit(source, count, stream)
constexpr uint32_t kStreamFailed = 0x0C04358A;    // math_load_byte_field(stream): non-zero when the stream failed
constexpr uint32_t kStreamFinish = 0x0C04357A;    // math_store_byte_field(stream): terminates a memory stream
constexpr uint32_t kFormatInteger = 0x0C043318;   // math_unsigned_divmod_helper(value, buffer, conversion, spec)
constexpr uint32_t kFormatFloat = 0x0C043B44;     // math_divmod_scaled_core(va_list slot, buffer, conversion, spec)
constexpr uint32_t kStringLength = 0x0C0442AC;    // math_zero_return(string): strlen

constexpr int32_t kMaxField = 512;
constexpr uint32_t kFpscrDoublePrecision = 0x00080000;   // FPSCR.PR

// The frame: saved r8..r14 and pr (32 bytes) above 208 bytes of locals.
constexpr uint32_t kFrameBytes = 240;
constexpr uint32_t kPiece = 0;          // word: length of the text already written of the conversion
constexpr uint32_t kText = 4;           // word: the conversion's text
constexpr uint32_t kZeroChar = 8;       // byte: '0', written for the zero padding
constexpr uint32_t kTextLength = 12;    // word
constexpr uint32_t kBufferWord = 16;    // word: the address of the buffer below
constexpr uint32_t kBuffer = 20;        // the converters' text buffer
constexpr uint32_t kSpec = 148;
constexpr uint32_t kStream = 192;
constexpr uint32_t kVaListSlot = kFrameBytes;   // the caller's fifth argument

// The conversion being formatted.
class ConversionSpec : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // Flags: 1 error (formatting stops), 2 '-', 4 '#', 8 '+', 0x10 ' '.
    uint8_t flags() const { return load<uint8_t>(at(0)); }
    void add_flags(uint8_t bits) const { store<uint8_t>(at(0), static_cast<uint8_t>(load<uint8_t>(at(0)) | bits)); }
    void clear_flags() const { store<uint8_t>(at(0), 0); }
    uint32_t pad_char() const { return at(1); }   // byte: ' ' or '0'
    void set_pad_char(uint8_t c) const { store<uint8_t>(at(1), c); }
    int32_t word(uint32_t offset) const { return load<int32_t>(at(offset)); }
    void set_word(uint32_t offset, int32_t v) const { store<int32_t>(at(offset), v); }
};
constexpr uint8_t kFlagError = 0x01, kFlagLeft = 0x02, kFlagAlternate = 0x04, kFlagPlus = 0x08, kFlagSpace = 0x10;
constexpr uint32_t kWidth = 4, kPrecision = 8, kSize = 12;        // size: 'h', 'l', 'L' or ' '
constexpr uint32_t kPrefixEnd = 16, kDigitsStart = 20;            // in the converted text
constexpr uint32_t kLeadingZeros = 28, kInnerZeros = 32, kTrailingZeros = 36, kPadding = 40;

void report(int32_t code) { store<int32_t>(kErrorWord, code); }

bool is_digit(uint32_t fmt) {
    return (load<uint8_t>(kCharClasses + load<uint8_t>(fmt)) & kDigitClass) != 0;
}

int32_t format_char(uint32_t fmt) { return load<int8_t>(fmt); }

// The library's va_arg: steps the list in its slot and returns the address of the argument word.
uint32_t next_argument(uint32_t slot) {
    constexpr uint32_t kAlignMask = 3;
    const uint32_t after = load<uint32_t>(slot) + 4;
    const uint32_t next = (after & kAlignMask) != 0 ? load<uint32_t>(slot) + 8 : after;
    store<uint32_t>(slot, next);
    return ((next - 4) & kAlignMask) != 0 ? next - 8 : next - 4;
}

// Reads a decimal field (width or precision) into spec word `offset`; a value that would pass 512 sets the error
// flag instead, the digits still being consumed.
uint32_t read_field_digits(uint32_t fmt, ConversionSpec spec, uint32_t offset) {
    spec.set_word(offset, 0);
    while (is_digit(fmt)) {
        const int32_t digit = format_char(fmt) - '0';
        const int32_t limit = game_div(kMaxField - digit, 10);
        ++fmt;
        if (limit >= spec.word(offset)) {
            spec.set_word(offset, static_cast<int32_t>(static_cast<uint32_t>(spec.word(offset)) * 10u +
                                                       static_cast<uint32_t>(digit)));
        } else {
            spec.add_flags(kFlagError);
            report(kErrorBadFormat);
        }
    }
    return fmt;
}

void emit(uint32_t source, uint32_t count, uint32_t stream) { call_game(kEmit, source, count, stream); }

// Emits one character at `source` while spec word `offset` is positive, counting it down.
void emit_repeated(uint32_t source, ConversionSpec spec, uint32_t offset, uint32_t stream) {
    while (spec.word(offset) > 0) {
        emit(source, 1, stream);
        spec.set_word(offset, spec.word(offset) - 1);
    }
}

bool is_unsigned_conversion(int32_t c) { return c == 'u' || c == 'X' || c == 'x' || c == 'o'; }

}  // namespace

// math_divide_wide_core (mode, callback, target, format; va_list on the stack): mode 1 writes into the memory at
// `target`; otherwise `target` is a stream whose characters go through `callback`. Returns the number of characters
// written, or -1 when the stream is unusable (the error word says why).
int32_t printf_core(uint32_t mode, uint32_t callback, uint32_t target, uint32_t format) {
    GuestFrame frame(kFrameBytes);
    const uint32_t vaList = frame[kVaListSlot];
    const ConversionSpec spec(frame[kSpec]);
    const uint32_t stream = frame[kStream];
    const uint32_t buffer = frame[kBuffer];
    store<uint32_t>(stream + 0, 0);
    store<uint32_t>(stream + 4, 0);
    store<uint32_t>(stream + 8, 0);
    spec.clear_flags();
    spec.set_pad_char(0);
    store<uint16_t>(spec.address() + 2, 0);
    spec.set_word(kWidth, 0);
    spec.set_word(kPrecision, 0);
    for (uint32_t offset = kPrefixEnd; offset <= kPadding; offset += 4) spec.set_word(offset, 0);

    if (mode == 0) {
        constexpr uint32_t kStreamFlags = 16;
        constexpr uint8_t kOpenBits = 0x07, kReadBit = 0x01, kWriteBit = 0x04;
        if (target == 0) {
            report(kErrorNoStream);
            return -1;
        }
        if ((load<uint8_t>(target + kStreamFlags) & kOpenBits) == 0) {
            report(kErrorNotOpen);
            return -1;
        }
        const uint8_t streamFlags = load<uint8_t>(target + kStreamFlags);
        if ((streamFlags & kWriteBit) == 0 && (streamFlags & kReadBit) != 0) {
            report(kErrorReadOnly);
            return -1;
        }
        store<uint32_t>(stream + 12, callback);
    }
    store<uint32_t>(stream + 0, mode);
    store<uint32_t>(stream + 4, target);
    store<uint32_t>(stream + 8, 0);
    spec.clear_flags();
    store<uint8_t>(frame[kZeroChar], '0');
    if (call_game<uint32_t>(kStreamFailed, stream) != 0) return -1;
    store<uint32_t>(frame[kBufferWord], buffer);

    uint32_t fmt = format;
    while (load<int8_t>(fmt) != 0 && call_game<uint32_t>(kStreamFailed, stream) == 0 &&
           (spec.flags() & kFlagError) == 0) {
        if (format_char(fmt) != '%') {
            // Literal text up to the next '%' or the end.
            uint32_t end = fmt;
            while (load<int8_t>(end) != 0 && format_char(end) != '%') ++end;
            store<uint32_t>(frame[kPiece], end);
            emit(fmt, end - fmt, stream);
            fmt = load<uint32_t>(frame[kPiece]);
            continue;
        }

        spec.clear_flags();
        ++fmt;
        spec.set_word(kPrefixEnd, static_cast<int32_t>(buffer));
        spec.set_word(kDigitsStart, static_cast<int32_t>(buffer));
        for (uint32_t offset = 24; offset <= kPadding; offset += 4) spec.set_word(offset, 0);

        // Flags.
        for (;;) {
            const int32_t c = format_char(fmt);
            if (c == '-') {
                spec.add_flags(kFlagLeft);
            } else if (c == '+') {
                spec.add_flags(kFlagPlus);
            } else if (c == ' ') {
                if ((spec.flags() & kFlagPlus) == 0) spec.add_flags(kFlagSpace);
            } else if (c == '#') {
                spec.add_flags(kFlagAlternate);
            } else {
                break;
            }
            ++fmt;
        }
        spec.set_pad_char(' ');
        if (format_char(fmt) == '0') {
            ++fmt;
            spec.set_pad_char('0');
        }

        // Width.
        spec.set_word(kWidth, 0);
        if (format_char(fmt) == '*') {
            const int32_t width = load<int32_t>(next_argument(vaList));
            spec.set_word(kWidth, width);
            if (width < 0) {
                spec.add_flags(kFlagLeft);
                spec.set_word(kWidth, static_cast<int32_t>(0u - static_cast<uint32_t>(spec.word(kWidth))));
            }
            if (spec.word(kWidth) > kMaxField) {
                spec.add_flags(kFlagError);
                report(kErrorBadFormat);
            }
            ++fmt;
        }
        if (is_digit(fmt)) fmt = read_field_digits(fmt, spec, kWidth);

        // Precision.
        spec.set_word(kPrecision, -1);
        if (format_char(fmt) == '.') {
            ++fmt;
            if (format_char(fmt) == '*') {
                const int32_t precision = load<int32_t>(next_argument(vaList));
                spec.set_word(kPrecision, precision);
                if (precision < 0) spec.set_word(kPrecision, -1);
                if (spec.word(kPrecision) > kMaxField) {
                    spec.add_flags(kFlagError);
                    report(kErrorBadFormat);
                }
                ++fmt;
            }
            if (is_digit(fmt)) fmt = read_field_digits(fmt, spec, kPrecision);
        }

        // Size.
        spec.set_word(kSize, ' ');
        {
            const int32_t c = format_char(fmt);
            if (c == 'h' || c == 'l' || c == 'L') {
                spec.set_word(kSize, c);
                ++fmt;
            }
        }

        const int32_t conversion = format_char(fmt);
        switch (conversion) {
        case 'd': case 'i': case 'o': case 'u': case 'x': case 'X': {
            const int32_t size = spec.word(kSize);
            uint32_t value;
            if (size == 'l') {
                value = load<uint32_t>(next_argument(vaList));
            } else if (size == 'h') {
                const bool isUnsigned = is_unsigned_conversion(format_char(fmt));
                const uint32_t word = load<uint32_t>(next_argument(vaList));
                value = isUnsigned ? (word & 0xFFFF)
                                   : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(word)));
            } else {
                value = load<uint32_t>(next_argument(vaList));
            }
            if (spec.word(kPrecision) == -1) spec.set_word(kPrecision, 1);
            {
                // The radix register of the converter (r8) holds the error code here, as in the original.
                LentRegister radix(8, kErrorBadFormat);
                call_game(kFormatInteger, value, buffer, format_char(fmt), spec.address());
            }
            store<uint32_t>(frame[kText], buffer);
            store<uint32_t>(frame[kTextLength], call_game<uint32_t>(kStringLength, buffer));
            break;
        }
        case 'f': case 'e': case 'E': case 'g': case 'G':
            call_game(kFormatFloat, vaList, buffer, format_char(fmt), spec.address());
            set_fpscr(&g_cpu, g_cpu.fpscr & ~kFpscrDoublePrecision);
            store<uint32_t>(frame[kText], buffer);
            store<uint32_t>(frame[kTextLength], call_game<uint32_t>(kStringLength, buffer));
            break;
        case 'c':
        case '%': {
            const uint32_t text = load<uint32_t>(frame[kBufferWord]);
            if (conversion == 'c')
                store<uint8_t>(text, static_cast<uint8_t>(load<uint32_t>(next_argument(vaList))));
            else
                store<uint8_t>(text, '%');
            store<uint32_t>(frame[kText], buffer);
            store<uint32_t>(frame[kTextLength], 1);
            spec.set_word(kDigitsStart, static_cast<int32_t>(buffer));
            spec.set_word(kInnerZeros, 0);
            spec.set_word(kPadding, spec.word(kWidth) - 1);
            break;
        }
        case 's': {
            const uint32_t text = load<uint32_t>(next_argument(vaList));
            store<uint32_t>(frame[kText], text);
            store<int32_t>(frame[kTextLength], call_game<int32_t>(kStringLength, text));
            const int32_t precision = spec.word(kPrecision);
            if (precision != -1 && precision < load<int32_t>(frame[kTextLength]))
                store<int32_t>(frame[kTextLength], spec.word(kPrecision));
            spec.set_word(kDigitsStart, static_cast<int32_t>(buffer));
            spec.set_word(kInnerZeros, 0);
            spec.set_word(kPadding, spec.word(kWidth) - load<int32_t>(frame[kTextLength]));
            break;
        }
        case 'p': {
            const uint32_t value = load<uint32_t>(next_argument(vaList));
            if (spec.word(kPrecision) == -1) spec.set_word(kPrecision, 1);
            {
                LentRegister radix(8, kErrorBadFormat);
                call_game(kFormatInteger, value, buffer, static_cast<uint32_t>('x'), spec.address());
            }
            store<uint32_t>(frame[kText], buffer);
            store<uint32_t>(frame[kTextLength], call_game<uint32_t>(kStringLength, buffer));
            break;
        }
        case 'n':
            store<uint32_t>(load<uint32_t>(next_argument(vaList)), load<uint32_t>(stream + 8));
            break;
        default:
            report(kErrorBadFormat);
            spec.add_flags(kFlagError);
            break;
        }

        // Output of the converted text with its padding.
        if (format_char(fmt) != 'n' && (spec.flags() & kFlagError) == 0) {
            if ((spec.flags() & kFlagLeft) == 0 && spec.word(kPadding) > 0)
                emit_repeated(spec.pad_char(), spec, kPadding, stream);
            const uint32_t zeroChar = frame[kZeroChar];
            if (spec.word(kLeadingZeros) == 0 && spec.word(kInnerZeros) == 0 && spec.word(kTrailingZeros) == 0) {
                emit(load<uint32_t>(frame[kText]), load<uint32_t>(frame[kTextLength]), stream);
            } else {
                const uint32_t text = load<uint32_t>(frame[kText]);
                const int32_t prefix = static_cast<int32_t>(static_cast<uint32_t>(spec.word(kPrefixEnd)) - text);
                store<int32_t>(frame[kPiece], prefix);
                if (prefix > 0) emit(text, static_cast<uint32_t>(prefix), stream);
                emit_repeated(zeroChar, spec, kLeadingZeros, stream);
                const int32_t middle = spec.word(kDigitsStart) - spec.word(kPrefixEnd);
                store<int32_t>(frame[kPiece], load<int32_t>(frame[kPiece]) + middle);
                if (middle > 0) emit(static_cast<uint32_t>(spec.word(kPrefixEnd)), static_cast<uint32_t>(middle), stream);
                emit_repeated(zeroChar, spec, kInnerZeros, stream);
                emit(static_cast<uint32_t>(spec.word(kDigitsStart)),
                     load<uint32_t>(frame[kTextLength]) - load<uint32_t>(frame[kPiece]), stream);
                emit_repeated(zeroChar, spec, kTrailingZeros, stream);
            }
            if ((spec.flags() & kFlagLeft) != 0 && spec.word(kPadding) > 0)
                emit_repeated(spec.pad_char(), spec, kPadding, stream);
        }
        ++fmt;
    }
    call_game(kStreamFinish, stream);
    return load<int32_t>(stream + 8);
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C042BD8, math_divide_wide_core, game::libc::printf_core)
