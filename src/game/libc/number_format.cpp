// The number-formatting half of the Katana SDK's C library (libsh4nlfzn): printf's output routine and the decimal
// conversion of doubles, done in software on big-endian multi-byte numbers.
//
// A number is a byte string, most significant byte first. The decimal conversion works on an unpacked double (unpack:
// a 16-bit binary exponent and a 64-bit mantissa with the leading bit at bit 7 of the first byte), builds the power of
// ten it needs from the tables at 0C12ADD0.. (calcnpw and its helpers), and turns 64-bit integers into digit strings
// (its). Every local buffer a callee writes through stays in the game's stack frame, at the original's offsets.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kMemcpy = 0x0C03CDA8;          // memcpy(destination, source, bytes) -> destination
constexpr uint32_t kMemset = 0x0C03CE68;          // mem_set_bytes(destination, value, bytes)
constexpr uint32_t kMemcmp = 0x0C044D24;          // memcmp(a, b, bytes): the sign of the first difference
constexpr uint32_t kMemcmpAlt = 0x0C044E60;       // memcmp_alt(a, b, bytes)
constexpr uint32_t kSubtract = 0x0C044CAC;        // sub(0, a, b, bytes): a -= b
constexpr uint32_t kAddBack = 0x0C045454;         // math_mult_divide_30(a, b, bytes): the step after a failed sub
constexpr uint32_t kShiftLeft = 0x0C0450BC;       // lsft(number, bytes): one bit left
constexpr uint32_t kShiftLeftBy = 0x0C044BE4;     // lsfts(number, bytes, bits)
constexpr uint32_t kShiftRight = 0x0C045600;      // rsft(number, bytes): one bit right
constexpr uint32_t kShiftRightBy = 0x0C044C54;    // rsfts(number, bytes, bits)
constexpr uint32_t kMultiply = 0x0C045104;        // mult64(exponent, mantissa, other exponent, other mantissa)
constexpr uint32_t kPow10 = 0x0C045568;           // pow10(n, exponent out, mantissa out)
constexpr uint32_t kScaleBytes = 0x0C0453D0;      // math_mult64_divide_54(number, bytes, bits)
constexpr uint32_t kUnpack = 0x0C044D58;          // unpack(sign out, exponent out, mantissa out); the double in dr4
constexpr uint32_t kTenToThe = 0x0C044C30;        // math_format_memcpy_jump(n, out): copies the 8-byte 10^n
constexpr uint32_t kAllZero = 0x0C0447DC;         // math_bytes_all_zero(bytes, count)
constexpr uint32_t kCalcnpw = 0x0C0447FC;         // calcnpw(exponent, mantissa, power, out)
constexpr uint32_t kPowerOfTen = 0x0C045190;      // math_power_of_ten(power, exponent out, mantissa out)
constexpr uint32_t kRoundAtBit = 0x0C0452E4;      // math_round_at_bit(number, bit) -> 1 on a carry out of the top
constexpr uint32_t kDivide = 0x0C044EE4;          // math_divide_numbers(exponent, mantissa, other exponent, other)

constexpr uint32_t kTopBit = 0x80;

uint32_t sign_extend_8(uint32_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }
uint32_t sign_extend_16(uint32_t value) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(value)));
}
int32_t halfword(uint32_t address) { return load<int16_t>(address); }

// The libsh4nlfzn conversion of a value 0..2047 bit position into its bit inside a byte: value & 7, with the sign of
// the value (negated, masked, negated back).
uint32_t bit_in_byte(int32_t bit) {
    const uint32_t value = static_cast<uint32_t>(bit);
    return bit >= 0 ? (value & 7) : 0u - ((0u - value) & 7);
}

// The double these routines take in dr4 is kept in the frame as its little-endian bytes (low word, then high word).
// The original's single moves to and from fr4/fr5 assume FPSCR.SZ = 0 when they store it on entry; with SZ = 1 they
// would store register pairs over its saved registers, so that is refused.
void require_single_moves(const char* what) {
    if (g_cpu.fpscr & FPSCR_SZ) sh4_fatal(what, g_cpu.pr);
}

// `fmov.s @(52,r15),fr5` and `fmov.s @(56,r15),fr4` as the generated code runs them, with the size mode in effect.
void load_double_registers(uint32_t value) {
    Sh4Ctx* c = &g_cpu;
    if (c->fpscr & FPSCR_SZ) {
        uint32_t* low = dpair(c, 5);
        low[0] = load<uint32_t>(value);
        low[1] = load<uint32_t>(value + 4);
        uint32_t* high = dpair(c, 4);
        high[0] = load<uint32_t>(value + 4);
        high[1] = load<uint32_t>(value + 8);
    } else {
        c->fr.u[5] = load<uint32_t>(value);
        c->fr.u[4] = load<uint32_t>(value + 4);
    }
}

// `sts fpscr` / `and #0xFFE7FFFF` / `lds fpscr`: single precision and single moves, before almost every call.
void clear_precision_and_size() {
    constexpr uint32_t kKeep = ~(FPSCR_PR | FPSCR_SZ);
    set_fpscr(&g_cpu, g_cpu.fpscr & kKeep);
}

// Decimal exponent estimate of the finite double at `value` (math_format_step_34 and its two steps, frexp and the
// integer part, in the original): trunc(trunc(binary exponent * 0.301)), where the binary exponent is frexp's, so the
// mantissa is in [0.5, 1). A zero has exponent 0. Native doubles replace the original's FPSCR.PR = 1 arithmetic.
int32_t decimal_exponent_estimate(uint32_t value) {
    uint64_t bits = static_cast<uint64_t>(load<uint32_t>(value)) | (static_cast<uint64_t>(load<uint32_t>(value + 4)) << 32);
    double x;
    std::memcpy(&x, &bits, sizeof x);
    if (!std::isfinite(x)) sh4_fatal("decimal exponent of a non-finite double", g_cpu.pr);
    int binaryExponent = 0;
    std::frexp(x, &binaryExponent);
    return static_cast<int32_t>(static_cast<double>(binaryExponent) * 0.301);
}

// Copies bytes `skip`.. of the 8-byte `number` to its start and clears the rest (a shift by `skip` whole bytes, which
// the originals write inline twice). Mirrors their signed counters and unsigned end test.
void drop_leading_bytes(uint32_t number, int32_t skip) {
    constexpr int32_t kBytes = 8;
    const int32_t keep = kBytes - skip;
    int32_t i = 0;
    if (keep > 0) {
        do {
            store<uint8_t>(number + static_cast<uint32_t>(i), load<uint8_t>(number + static_cast<uint32_t>(i + skip)));
            ++i;
        } while (i < keep);
    }
    const uint32_t end = number + kBytes;
    for (uint32_t p = number + static_cast<uint32_t>(i); p < end; ++p) store<uint8_t>(p, 0);
}

}  // namespace

// math_copy_result_words (source, count, stream): printf's output routine. A stream record in memory mode (+0 = 1)
// gets the `count` bytes copied to its write pointer (+4), which advances, and its count (+8) grows by `count`;
// otherwise every byte goes through the stream's put routine (+12)(byte sign-extended, +4), counted one by one, and
// a put that returns -1 stops the output. Returns what the original leaves in r0: memcpy's result, the last put's,
// or the mode word when there is nothing to put.
uint32_t printf_emit(uint32_t source, int32_t count, uint32_t stream) {
    constexpr uint32_t kMemoryMode = 1, kPutFailed = 0xFFFFFFFF;
    constexpr uint32_t kMode = 0, kTarget = 4, kWritten = 8, kPut = 12;
    GuestFrame frame(20);   // r11..r14 and pr
    const uint32_t mode = load<uint32_t>(stream + kMode);
    if (mode == kMemoryMode) {
        const uint32_t result = call_game<uint32_t>(kMemcpy, load<uint32_t>(stream + kTarget), source, count);
        store<uint32_t>(stream + kTarget, load<uint32_t>(stream + kTarget) + static_cast<uint32_t>(count));
        store<uint32_t>(stream + kWritten, load<uint32_t>(stream + kWritten) + static_cast<uint32_t>(count));
        return result;
    }
    uint32_t result = mode;
    for (int32_t i = 0; i < count; ++i) {
        const int32_t byte = load<int8_t>(source++);
        result = call_game<uint32_t>(load<uint32_t>(stream + kPut), byte, load<uint32_t>(stream + kTarget));
        if (result == kPutFailed) return result;
        store<uint32_t>(stream + kWritten, load<uint32_t>(stream + kWritten) + 1);
    }
    return result;
}

// lsft (number, bytes): shifts the number one bit left; returns the bit shifted out of the top (0 or 1).
uint32_t lsft(uint32_t number, uint32_t bytes) {
    uint32_t carry = 0;
    for (uint32_t p = number + bytes - 1; p >= number; --p) {
        const uint32_t byte = load<uint8_t>(p);
        store<uint8_t>(p, static_cast<uint8_t>((byte << 1) | (carry != 0 ? 1 : 0)));
        carry = byte & kTopBit;
    }
    return carry != 0 ? 1 : 0;
}

// lsfts (number, bytes, bits): shifts the number `bits` (cut to 16 bits) left, at most 8; returns 1 when bits were
// shifted out of the top. A shift of 8 does nothing and returns r0 as the caller left it, as the original does.
uint32_t lsfts(uint32_t number, uint32_t bytes, uint32_t bits) {
    const uint32_t back = sign_extend_16(8 - bits);   // the shift the bits leaving a byte need to enter the next
    if (back == 0) return g_cpu.r[0];
    const uint32_t leaving = op_shad(0xFF, back);
    const uint32_t shift = sign_extend_16(bits);
    uint32_t carry = 0;
    for (uint32_t p = number + bytes - 1; p >= number; --p) {
        const uint32_t byte = sign_extend_8(load<uint8_t>(p));
        store<uint8_t>(p, static_cast<uint8_t>(op_shld(byte, shift) | carry));
        carry = op_shld(byte & leaving & 0xFF, 0 - back);
    }
    return (carry & 0xFF) != 0 ? 1 : 0;
}

// math_format_leaf_12 (bytes, count): 1 when the `count` bytes are all zero (or `count` <= 0), else 0.
uint32_t bytes_all_zero(uint32_t bytes, int32_t count) {
    for (int32_t i = 0; i < count; ++i)
        if (load<uint8_t>(bytes + static_cast<uint32_t>(i)) != 0) return 0;
    return 1;
}

// math_format_leaf_26 (the double in dr4, high word in fr4): 0 for a finite value, 1 for a NaN, 2 for an infinity.
uint32_t double_nonfinite_kind(float high, float low) {
    constexpr uint32_t kExponent = 0x7FF00000, kMantissaHigh = 0x000FFFFF;
    require_single_moves("math_format_leaf_26 with FPSCR.SZ = 1");
    const uint32_t highBits = float_bits(high), lowBits = float_bits(low);
    if ((highBits & kExponent) != kExponent) return 0;
    if ((highBits & kMantissaHigh) != 0 || lowBits != 0) return 1;
    return 2;
}

// math_calcnpw_divide_102 (number, bit): rounds the number at bit position `bit` (0 = the top bit of the first byte):
// when that bit is set and so is one of the two bits below it in its byte, or the bit at `bit` - 1, a one is added at
// bit `bit` - 1, carrying upwards. Returns 1 when the carry leaves the top of the number, else 0. (The bit tests are
// the library's, not exact round-to-nearest.)
uint32_t round_at_bit(uint32_t number, int32_t bit) {
    const uint32_t byteAt = number + static_cast<uint32_t>(game_div(bit, 8));
    const uint32_t mask = op_shad(kTopBit, 0u - bit_in_byte(bit)) & 0xFF;
    const uint32_t below = (mask >> 1) & 0xFF;
    const uint32_t twoBelow = (below >> 1) & 0xFF;
    const int32_t bitBelow = static_cast<int32_t>(static_cast<uint32_t>(bit) - 1);
    uint32_t p = number + static_cast<uint32_t>(game_div(bitBelow, 8));
    uint32_t addend = op_shad(kTopBit, 0u - bit_in_byte(bitBelow));
    bool roundUp = false;
    if ((load<uint8_t>(byteAt) & mask) != 0) {
        const uint32_t current = load<uint8_t>(byteAt);
        if ((current & below) != 0 || (twoBelow & current) != 0)
            roundUp = true;
        else if ((load<uint8_t>(p) & addend & 0xFF) != 0)
            roundUp = true;
    }
    if (!roundUp) return 0;
    // Clear the set bits from `bit` - 1 upwards, then set the first clear one.
    while ((load<uint8_t>(p) & addend & 0xFF) != 0 && p >= number) {
        const uint32_t cleared = sign_extend_8(load<uint8_t>(p)) & ~addend;
        addend <<= 1;
        store<uint8_t>(p, static_cast<uint8_t>(cleared));
        if ((addend & 0xFF) == 0) {
            addend = 1;
            --p;
        }
    }
    if (p < number) return 1;
    store<uint8_t>(p, static_cast<uint8_t>(sign_extend_8(load<uint8_t>(p)) | addend));
    return 0;
}

// math_calcnpw_shift_172 (exponent, mantissa, other exponent, other mantissa): the long division of the two 8-byte
// mantissas, other / mantissa, bit by bit over 66 rounds into a 16-byte quotient (a remainder left over sets bit 0x20
// of its byte 12, the sticky bit); the exponent halfword becomes other exponent - exponent, and the quotient is
// normalised (shifted left until its byte 4 has its top bit, the exponent decreasing) unless it is zero. Its bytes
// 4..12 are copied over the mantissa. Returns memcpy's result.
uint32_t divide_numbers(uint32_t exponent, uint32_t mantissa, uint32_t otherExponent, uint32_t other) {
    constexpr int32_t kRounds = 66;
    GuestFrame frame(88);   // r8..r14, pr and 56 bytes of locals
    const int16_t dividendExponent = static_cast<int16_t>(otherExponent);
    const uint32_t remainder = frame[44];   // 12 bytes: 4 zero bytes, then the dividend
    const uint32_t divisor = frame[32];     // 12 bytes: 4 zero bytes, then the divisor
    const uint32_t quotient = frame[16];    // 16 bytes
    call_game(kMemset, remainder, 0, 4);
    call_game(kMemcpy, remainder + 4, other, 8);
    call_game(kMemset, divisor, 0, 4);
    call_game(kMemcpy, divisor + 4, mantissa, 8);
    call_game(kMemset, quotient, 0, 16);
    const uint32_t lowByte = quotient + 11;
    for (int32_t round = kRounds; round != 0; --round) {
        call_game(kShiftLeft, quotient, 12);
        if (call_game<int32_t>(kSubtract, 0, remainder, divisor, 12) >= 0)
            store<uint8_t>(lowByte, static_cast<uint8_t>(load<uint8_t>(lowByte) + 1));
        else
            call_game(kAddBack, remainder, divisor, 12);
        call_game(kShiftLeft, remainder, 12);
    }
    for (int32_t i = 2; i != 0; --i) call_game(kShiftRight, quotient, 16);

    bool sticky = false;
    for (uint32_t i = 0; i < 12 && !sticky; ++i) sticky = load<uint8_t>(remainder + i) != 0;
    if (sticky) store<uint8_t>(quotient + 12, static_cast<uint8_t>(load<uint8_t>(quotient + 12) | 0x20));
    store<uint16_t>(exponent, static_cast<uint16_t>(dividendExponent - halfword(exponent)));

    bool nonzero = false;
    for (uint32_t i = 4; i <= 12 && !nonzero; ++i) nonzero = load<uint8_t>(quotient + i) != 0;
    if (nonzero) {
        const uint32_t top = quotient + 4;
        while ((load<uint8_t>(top) & kTopBit) == 0) {
            call_game(kShiftLeft, top, 9);
            store<uint16_t>(exponent, static_cast<uint16_t>(load<uint16_t>(exponent) - 1));
        }
    }
    return call_game<uint32_t>(kMemcpy, mantissa, quotient + 4, 9);
}

// math_calcnpw_mult_132 (power, exponent out, mantissa out): 10^power as an exponent halfword and an 8-byte mantissa.
// |power| = 27 * chunks + rest: the product of the table entries 10^(27 * 2^k) (0C12AE50 / 0C12ADD0; the second half
// of each table for a negative power) for the set bits of `chunks`, each product rounded at bit 64, times pow10(rest)
// - for a negative power with a rest, starting from the entry at 0C12AE60 / 0C12AE10 with rest = 27 - rest. Returns
// memcpy's result.
uint32_t power_of_ten(int32_t power, uint32_t exponentOut, uint32_t mantissaOut) {
    constexpr int32_t kChunk = 27;
    constexpr uint32_t kChunkExponents = 0x0C12AE50, kChunkMantissas = 0x0C12ADD0;   // 8 entries per sign
    constexpr uint32_t kNegativeExponent = 0x0C12AE60, kNegativeMantissa = 0x0C12AE10;
    constexpr int32_t kChunkBits = 8;
    GuestFrame frame(72);   // r8..r14, pr and 40 bytes of locals
    const uint32_t exponent = frame[0];   // halfword
    const uint32_t number = frame[28];    // 9 bytes
    uint32_t negative = 0;
    if (power < 0) {
        power = static_cast<int32_t>(0u - static_cast<uint32_t>(power));
        negative = 1;
    }
    int32_t chunks = game_div(power, kChunk);
    int32_t rest = game_mod(power, kChunk);
    if (negative == 1 && rest != 0) {
        rest = kChunk - rest;
        store<uint16_t>(exponent, load<uint16_t>(kNegativeExponent));
        call_game(kMemcpy, number, kNegativeMantissa, 8);
        store<uint8_t>(number + 8, 0);
    } else {
        call_game(kMemset, number, 0, 9);
        store<uint8_t>(number, static_cast<uint8_t>(load<uint8_t>(number) | kTopBit));   // 1.0
        store<uint16_t>(exponent, 0);
    }
    // A rounding carry out of the top: one more in the exponent and the leading bit set again.
    const auto carry_out = [&] {
        store<uint16_t>(exponent, static_cast<uint16_t>(load<uint16_t>(exponent) + 1));
        store<uint8_t>(number, static_cast<uint8_t>(load<uint8_t>(number) | kTopBit));
    };
    uint32_t chunkExponent = kChunkExponents + negative * 16, chunkMantissa = kChunkMantissas + negative * 64;
    for (int32_t k = 0; k < kChunkBits; ++k) {
        if (chunks & 1) {
            call_game(kMultiply, exponent, number, halfword(chunkExponent), chunkMantissa);
            if (call_game<uint32_t>(kRoundAtBit, number, 64) != 0) carry_out();
        }
        chunks >>= 1;
        chunkExponent += 2;
        chunkMantissa += 8;
    }
    if (rest != 0) {
        call_game(kPow10, rest, exponentOut, mantissaOut);
        call_game(kMultiply, exponent, number, halfword(exponentOut), mantissaOut);
        if (call_game<uint32_t>(kRoundAtBit, number, 64) == 1) carry_out();
    }
    store<uint16_t>(exponentOut, load<uint16_t>(exponent));
    return call_game<uint32_t>(kMemcpy, mantissaOut, number, 8);
}

// calcnpw (exponent, mantissa, power, out): the number (exponent halfword, mantissa) multiplied by 10^power (divided
// by 10^-power for power <= 0) and turned into an 8-byte integer: shifted right by its exponent with a byte shift and
// a bit shift, then rounded at bit 64. Writes the 8 bytes to `out`; returns memcpy's result.
uint32_t calcnpw(uint32_t exponent, uint32_t mantissa, int32_t power, uint32_t out) {
    constexpr int32_t kFractionBits = 63;
    GuestFrame frame(52);   // r11..r14, pr and 32 bytes of locals
    const uint32_t scale = frame[0];   // halfword: the exponent of 10^|power|, then of the product
    const uint32_t number = frame[20]; // 12 bytes
    store<uint16_t>(frame[4], static_cast<uint16_t>(exponent));
    store<uint32_t>(frame[8], mantissa);
    store<uint32_t>(frame[12], out);
    store<uint16_t>(frame[16], 8);
    if (power > 0) {
        call_game(kPowerOfTen, power, scale, number);
        call_game(kDivide, scale, number, halfword(frame[4]), load<uint32_t>(frame[8]));
    } else {
        call_game(kPowerOfTen, 0u - static_cast<uint32_t>(power), scale, number);
        call_game(kMultiply, scale, number, halfword(frame[4]), load<uint32_t>(frame[8]));
    }
    const uint32_t shift = static_cast<uint32_t>(kFractionBits - halfword(scale));
    uint32_t ladder = 0;
    const uint32_t byteShift = signed_divide_16(shift, sign_extend_16(load<uint16_t>(frame[16])), ladder);
    call_game(kScaleBytes, number, 9, 66 - static_cast<int32_t>(sign_extend_16(shift)));

    // Move the bytes down by `byteShift` (16-bit counters, as the original's), then clear the bytes above.
    const int32_t bytesDown = static_cast<int32_t>(sign_extend_16(byteShift));
    uint32_t i = 8;
    if (8 >= bytesDown) {
        do {
            i = sign_extend_16(i);
            store<uint8_t>(number + i, load<uint8_t>(number + (i - static_cast<uint32_t>(bytesDown))));
            --i;
        } while (static_cast<int32_t>(sign_extend_16(i)) >= bytesDown);
    }
    uint32_t clear = number + sign_extend_16(i) + 1;
    if (static_cast<int32_t>(sign_extend_16(i)) >= 0) {
        do {
            --i;
            store<uint8_t>(--clear, 0);
        } while (static_cast<int32_t>(sign_extend_16(i)) >= 0);
    }
    call_game(kShiftRightBy, number, 9, shift - (byteShift << 3));
    store<uint16_t>(scale, kFractionBits);
    call_game(kRoundAtBit, number, 64);
    return call_game<uint32_t>(kMemcpy, load<uint32_t>(frame[12]), number, 8);
}

// its (value, out, digits): the 8-byte integer `value` as `digits` decimal digits at `out` (NUL-terminated, leading
// zeros), produced from the last digit backwards by comparing and subtracting the 8-byte powers of ten of the table at
// 0C12AC68 (each digit as 8 + 4 + 2 + 1 times the power, the power halved between tries). Once the remainder reaches
// zero the remaining digits are zeros. Returns what the original leaves in r0: the last callee's result.
uint32_t its(uint32_t value, uint32_t out, int32_t digits) {
    constexpr uint32_t kPowers = 0x0C12AC68;   // 8 bytes per power of ten
    constexpr int32_t kTries = 4;
    GuestFrame frame(76);   // r8..r14, pr and 44 bytes of locals
    const uint32_t remainder = frame[36];   // 8 bytes
    const uint32_t power = frame[28];       // 8 bytes
    uint32_t nonzero = 1;   // sub's last result
    uint32_t cursor = out + static_cast<uint32_t>(digits);
    store<uint8_t>(cursor, 0);
    uint32_t result = call_game<uint32_t>(kMemcpy, remainder, value, 8);
    int32_t index = digits - 1;
    uint32_t entry = kPowers + static_cast<uint32_t>(index) * 8;
    int32_t place = index + 1;
    while (index >= 0) {
        const int32_t skip = 8 - (game_div(place, 5) + 1) * 2;   // leading bytes the power does not use
        const int32_t length = 8 - skip;
        const uint32_t s = static_cast<uint32_t>(skip);
        result = call_game<uint32_t>(kMemcpy, power + s, entry + s, length);
        uint32_t digit = 0;
        int32_t weight = 8;
        for (int32_t tries = 0;;) {
            result = call_game<uint32_t>(kMemcmp, remainder + s, power + s, length);
            if (static_cast<int32_t>(result) >= 0) {
                result = nonzero = call_game<uint32_t>(kSubtract, 0, remainder + s, power + s, length);
                digit += static_cast<uint32_t>(weight);
            }
            weight = (weight + (weight < 0 ? 1 : 0)) >> 1;
            if (weight == 0) break;
            result = call_game<uint32_t>(kShiftRightBy, power + s, length, 1);
            if (++tries >= kTries) break;
        }
        store<uint8_t>(--cursor, static_cast<uint8_t>(digit + '0'));
        if (nonzero == 0) {
            while (--cursor >= out) store<uint8_t>(cursor, '0');
            return result;
        }
        --index;
        entry -= 8;
        --place;
    }
    return result;
}

// math_format_decimal_core (digits, out, exponent out, sign out; the double in dr4): the decimal form of the double
// with `digits` significant digits: the 8-byte integer of its digits at `out`, its decimal exponent (that of the last
// digit) at `exponent out` and its sign (1 or -1) at `sign out`. Returns 0; for an infinity 1 or -1 by its sign, 2
// for a NaN. Zero gives eight zero bytes and exponent 0. The digits come from calcnpw, the exponent being corrected
// until the result lies between 10^(digits - 1) and 10^digits. FPSCR.PR and SZ are cleared before each call.
int32_t format_decimal(int32_t digits, uint32_t out, uint32_t exponentOut, uint32_t signOut, float high, float low) {
    constexpr int16_t kSpecialExponent = 2047, kExponentBias = 1023;
    constexpr uint8_t kInfinityByte = 240;   // byte 6 of an infinity: the exponent's low bits, no mantissa
    constexpr int32_t kBytesPerDivision = 8;
    require_single_moves("math_format_decimal_core with FPSCR.SZ = 1");
    GuestFrame frame(92);   // r8..r14, pr and 60 bytes of locals
    const uint32_t binaryExponent = frame[0];   // halfword, from unpack
    const uint32_t candidate = frame[20];       // 8 bytes
    const uint32_t lowerBound = frame[28];      // 8 bytes: 10^(digits - 1)
    const uint32_t upperBound = frame[36];      // 8 bytes: 10^digits
    const uint32_t mantissa = frame[44];        // 8 bytes, from unpack
    const uint32_t value = frame[52];           // the double's 8 bytes
    const uint32_t top = value + 7;             // sign and high exponent bits
    store<uint32_t>(value, float_bits(low));
    store<uint32_t>(value + 4, float_bits(high));
    int16_t corrected = 0;   // the exponent was raised once: do not lower it again

    if ((load<uint8_t>(top) & 0x7F) == 0 && call_game<uint32_t>(kAllZero, value, 7) != 0) {
        const uint32_t end = out + 8;
        for (uint32_t p = out; p < end; ++p) store<uint8_t>(p, 0);
        store<uint32_t>(exponentOut, 0);
        store<int8_t>(signOut, (load<uint8_t>(top) & kTopBit) != 0 ? -1 : 1);
        return 0;
    }

    load_double_registers(value);
    clear_precision_and_size();
    call_game(kUnpack, signOut, binaryExponent, mantissa);
    if (load<int8_t>(signOut) == -1) store<uint8_t>(top, static_cast<uint8_t>(load<uint8_t>(top) & 0x7F));
    if (load<int16_t>(binaryExponent) == kSpecialExponent) {
        if (load<uint8_t>(value + 6) != kInfinityByte) return 2;
        clear_precision_and_size();
        if (call_game<uint32_t>(kAllZero, value, 6) == 0) return 2;
        const int8_t sign = load<int8_t>(signOut);
        if (sign == 1) return 1;
        if (sign == -1) return -1;
        // any other sign byte goes on as a finite value
    }

    const int16_t unbiased = static_cast<int16_t>(load<int16_t>(binaryExponent) - kExponentBias);
    store<int16_t>(binaryExponent, unbiased);
    int32_t decimalExponent = decimal_exponent_estimate(value);
    if (unbiased < 0) decimalExponent -= 1;

    clear_precision_and_size();
    store<uint8_t>(mantissa + 7, 0);
    store<int32_t>(exponentOut, decimalExponent - digits + 1);
    call_game(kTenToThe, digits, upperBound);
    const int32_t upperSkip = game_div(digits, kBytesPerDivision);
    drop_leading_bytes(upperBound, upperSkip);
    clear_precision_and_size();
    call_game(kShiftLeftBy, upperBound, 8, digits - upperSkip * 8);

    clear_precision_and_size();
    call_game(kTenToThe, digits - 1, lowerBound);
    const int32_t lowerSkip = game_div(digits - 1, kBytesPerDivision);
    drop_leading_bytes(lowerBound, lowerSkip);
    clear_precision_and_size();
    call_game(kShiftLeftBy, lowerBound, 8, digits - lowerSkip * 8 - 1);

    for (;;) {
        clear_precision_and_size();
        call_game(kCalcnpw, halfword(binaryExponent), mantissa, load<int32_t>(exponentOut), out);
        clear_precision_and_size();
        call_game(kMemcpy, candidate, out, 8);
        clear_precision_and_size();
        if (call_game<int32_t>(kMemcmpAlt, candidate, upperBound, 8) > 0) {   // too many digits
            corrected = 1;
            store<int32_t>(exponentOut, load<int32_t>(exponentOut) + 1);
            continue;
        }
        clear_precision_and_size();
        call_game(kMemcpy, candidate, out, 8);
        clear_precision_and_size();
        if (call_game<int32_t>(kMemcmpAlt, candidate, upperBound, 8) == 0) {   // exactly 10^digits
            const int32_t raised = load<int32_t>(exponentOut) + 1;
            store<int32_t>(exponentOut, raised);
            clear_precision_and_size();
            call_game(kCalcnpw, halfword(binaryExponent), mantissa, raised, out);
            return 0;
        }
        clear_precision_and_size();
        call_game(kMemcpy, candidate, out, 8);
        clear_precision_and_size();
        if (call_game<int32_t>(kMemcmpAlt, candidate, lowerBound, 8) >= 0) return 0;
        if (corrected != 0) return 0;
        store<int32_t>(exponentOut, load<int32_t>(exponentOut) - 1);   // too few digits
    }
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C043522, math_copy_result_words, game::libc::printf_emit)
VS2_GAME_FUNCTION(0x0C0450BC, lsft, game::libc::lsft)
VS2_GAME_FUNCTION(0x0C044BE4, lsfts, game::libc::lsfts)
VS2_GAME_FUNCTION(0x0C0447DC, math_format_leaf_12, game::libc::bytes_all_zero)
VS2_GAME_FUNCTION(0x0C045078, math_format_leaf_26, game::libc::double_nonfinite_kind)
VS2_GAME_FUNCTION(0x0C0452E4, math_calcnpw_divide_102, game::libc::round_at_bit)
VS2_GAME_FUNCTION(0x0C044EE4, math_calcnpw_shift_172, game::libc::divide_numbers)
VS2_GAME_FUNCTION(0x0C045190, math_calcnpw_mult_132, game::libc::power_of_ten)
VS2_GAME_FUNCTION(0x0C0447FC, calcnpw, game::libc::calcnpw)
VS2_GAME_FUNCTION(0x0C0442BC, its, game::libc::its)
VS2_GAME_FUNCTION(0x0C0443EC, math_format_decimal_core, game::libc::format_decimal)
