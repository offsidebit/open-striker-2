// The C library's (libsh4nlfzn) arithmetic on numbers kept as big-endian byte strings, used by printf's
// floating-point conversion (math_format_decimal_core, calcnpw): a double is unpacked into a sign, a binary exponent
// and a 7-byte mantissa, multiplied by powers of ten from a table, and turned into decimal digits.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "runtime.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kMemcpy = 0x0C03CDA8;      // memcpy(dst, src, count)
constexpr uint32_t kMemset = 0x0C03CE68;      // mem_set_bytes(dst, value, count)
constexpr uint32_t kLsft = 0x0C0450BC;        // lsft(bytes, count): shifts left by one bit
constexpr uint32_t kLsfts = 0x0C044BE4;       // lsfts(bytes, count, bits): shifts left by `bits`
constexpr uint32_t kMult = 0x0C04549C;        // mult(a, b, product)
constexpr uint32_t kRoundAtBit = 0x0C0453D0;  // math_mult64_divide_54(bytes, count, bit)
constexpr uint32_t kAddBytes = 0x0C045454;    // math_mult_divide_30(dst, src, count)
constexpr uint32_t kPutHalfword = 0x0C04564C; // math_mult_leaf_14(dst, &halfword)
constexpr uint32_t kPutWord = 0x0C045174;     // math_unpack_leaf_13(dst, &word)
constexpr uint32_t kPow10Entry = 0x0C044C30;  // math_format_memcpy_jump(n, dst)

constexpr uint32_t kPow10Table = 0x0C12ACF0;  // 8 bytes per power of ten

// memcmp's loop: `count` (> 0) bytes compared until a pair differs; the difference of the last pair compared, as
// unsigned bytes.
int32_t compare_bytes(uint32_t a, uint32_t b, uint32_t count, uint32_t loopHead) {
    if (count == 0) return 0;
    for (uint32_t i = 0; i < count;) {
        const int8_t right = load<int8_t>(b++);
        const int8_t left = load<int8_t>(a++);
        if (left != right) break;
        if (++i < count) loop_back_edge(loopHead);
    }
    return static_cast<int32_t>(load<uint8_t>(a - 1)) - static_cast<int32_t>(load<uint8_t>(b - 1));
}

}  // namespace

// memcmp @0C044D24.
int32_t memcmp(uint32_t a, uint32_t b, uint32_t count) { return compare_bytes(a, b, count, 0x0C044D36); }

// memcmp_alt @0C044E60: a second copy of memcmp.
int32_t memcmp_alt(uint32_t a, uint32_t b, uint32_t count) { return compare_bytes(a, b, count, 0x0C044E72); }

// sub: a -= b over `count` bytes, from the last byte up with a borrow. Returns -1 when a borrow is left and
// `allowNegative` is 0, else 0 when the difference is zero and 1 otherwise.
int32_t sub(uint32_t allowNegative, uint32_t a, uint32_t b, uint32_t count) {
    GuestFrame frame(20);   // r14, r13, r12, then two words
    uint32_t right = b + count - 1;
    uint32_t out = a + count;
    uint32_t borrow = 0;
    bool zero = true;
    for (uint32_t left = a + count - 1; left >= a; --left, --right) {
        int32_t difference = static_cast<int32_t>(load<uint8_t>(left)) - static_cast<int32_t>(load<uint8_t>(right)) -
                             static_cast<int32_t>(borrow);
        if (difference >= 0) {
            borrow = 0;
        } else {
            difference += 256;
            borrow = 1;
        }
        if (difference != 0) zero = false;
        store<uint8_t>(--out, static_cast<uint8_t>(difference));
        if (left - 1 >= a) loop_back_edge(0x0C044CCC);
    }
    if (borrow == 1 && allowNegative == 0) return -1;
    return zero ? 0 : 1;
}

// rsft: shifts the `count` bytes at `bytes` right by one bit (count <= 0 does nothing). Returns the bit shifted out.
uint32_t rsft(uint32_t bytes, int32_t count) {
    GuestFrame frame(16);   // r14, r13, r12, then the byte pointer
    uint32_t carry = 0;
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t byte = load<uint8_t>(bytes);
        store<uint8_t>(bytes, static_cast<uint8_t>(byte >> 1));
        if (carry != 0) store<uint8_t>(bytes, static_cast<uint8_t>(load<int8_t>(bytes) | 0x80));
        carry = byte & 1;
        ++bytes;
        if (i + 1 < count) loop_back_edge(0x0C04561A);
    }
    return carry;
}

// rsfts: shifts the `count` bytes at `bytes` right by `bits` (1..7). With bits = 8 nothing happens. (The original
// returns whether any 1 bit was shifted out; its callers do not read it, and with bits = 8 it leaves r0 as it was.)
void rsfts(uint32_t bytes, int32_t count, uint32_t bits) {
    GuestFrame frame(12);   // r14, r13, r12
    const uint32_t up = static_cast<uint32_t>(static_cast<int16_t>(8 - bits));   // the carry's shift left
    if (up == 0) return;
    const uint32_t lowMask = op_shad(255, 0 - up);
    const uint32_t down = 0 - static_cast<uint32_t>(static_cast<int16_t>(bits));
    uint32_t carry = 0;
    for (int32_t i = 0; i < count;) {
        const uint32_t byte = load<uint8_t>(bytes);
        const uint32_t low = static_cast<uint32_t>(load<int8_t>(bytes)) & lowMask;
        ++i;
        store<uint8_t>(bytes, static_cast<uint8_t>(logical_shift(byte, down)));
        store<uint8_t>(bytes, static_cast<uint8_t>(static_cast<uint32_t>(load<int8_t>(bytes)) | carry));
        carry = logical_shift(low & 0xFF, up);
        ++bytes;
        if (i < count) loop_back_edge(0x0C044C72);
    }
}

// math_mult_leaf_14: the halfword at `halfword` stored big-endian at `dst` (the halfword is read for each byte).
void put_halfword_big_endian(uint32_t dst, uint32_t halfword) {
    const uint32_t end = dst + 2;
    for (uint32_t shift = 8;; shift -= 8) {
        store<uint8_t>(dst, static_cast<uint8_t>(logical_shift(load<uint16_t>(halfword), 0 - shift)));
        if (++dst >= end) break;
        loop_back_edge(0x0C045654);
    }
}

// math_unpack_leaf_13: the word at `word` stored big-endian at `dst` (the word is read for each byte).
void put_word_big_endian(uint32_t dst, uint32_t word) {
    const uint32_t end = dst + 4;
    for (uint32_t shift = 24;; shift -= 8) {
        store<uint8_t>(dst, static_cast<uint8_t>(logical_shift(load<uint32_t>(word), 0 - shift)));
        if (++dst >= end) break;
        loop_back_edge(0x0C04517C);
    }
}

// math_mult_divide_30: dst += src over `count` bytes, from the last byte up; each byte's carry is the sum / 256
// (math_div_int). The carry out of the first byte is dropped.
void add_bytes(uint32_t dst, uint32_t src, uint32_t count) {
    GuestFrame frame(12);   // r14, r13, pr
    uint32_t right = src + count - 1;
    uint32_t carry = 0;
    for (uint32_t left = dst + count - 1; left >= dst; --left, --right) {
        const uint32_t addend = load<uint8_t>(right);
        const uint32_t sum = load<uint8_t>(left) + addend + carry;
        store<uint8_t>(left, static_cast<uint8_t>(sum));
        carry = static_cast<uint32_t>(game_div(static_cast<int32_t>(sum), 256));
        if (left - 1 >= dst) loop_back_edge(0x0C04546E);
    }
}

// math_mult64_divide_54: rounds the `count`-byte number at `bytes` at bit `bit` (bit 0 = the top bit of the first
// byte): when that bit is clear and any bit below it in the same byte, or any later byte, is set, the bit is set.
// (C division and remainder by 8 pick the byte and the bit, so a negative `bit` addresses bytes before the number.)
void round_at_bit(uint32_t bytes, uint32_t count, int32_t bit) {
    GuestFrame frame(12);   // r14, r13, pr
    const uint32_t at = bytes + static_cast<uint32_t>(game_div(bit, 8));
    const int32_t inByte = bit >= 0 ? (bit & 7) : -((-bit) & 7);
    const uint32_t mask = op_shad(128, static_cast<uint32_t>(-inByte));
    if ((load<uint8_t>(at) & (mask & 0xFF)) != 0) return;
    uint32_t below = 0;
    for (uint32_t m = mask; (m & 0xFF) != 0; m = (m & 0xFF) >> 1) {
        loop_back_edge(0x0C04540E);
        below |= m;
    }
    if ((load<uint8_t>(at) & (below & 0xFF)) != 0) {
        store<uint8_t>(at, static_cast<uint8_t>(static_cast<uint32_t>(load<int8_t>(at)) | mask));
        return;
    }
    const uint32_t end = bytes + count;
    for (uint32_t p = at + 1; p < end; ++p) {
        loop_back_edge(0x0C045430);
        if (load<int8_t>(p) != 0) {
            store<uint8_t>(at, static_cast<uint8_t>(static_cast<uint32_t>(load<int8_t>(at)) | mask));
            return;
        }
    }
}

// mult: the 16-byte product of the 8-byte numbers a and b at `product`, by schoolbook multiplication: for each
// non-zero byte of b (last first) a row of partial products is built in the frame with math_mult_leaf_14 and
// added in with math_mult_divide_30 (the first row, b's last byte, is copied). The original saves and restores MACL.
void mult(uint32_t a, uint32_t b, uint32_t product) {
    constexpr uint32_t kFrameBytes = 60;   // r14..r8, pr, macl, then the halfword, a, and the 16-byte row
    const SavedMacl macl;
    GuestFrame frame(kFrameBytes);
    const uint32_t halfword = frame[0], row = frame[8];
    store<uint32_t>(frame[4], a);
    call_game(kMemset, product, 0u, 16u);
    for (int32_t i = 7; i >= 0; --i) {
        const uint32_t multiplier = load<uint8_t>(b + static_cast<uint32_t>(i));
        if (multiplier != 0) {
            call_game(kMemset, row, 0u, 16u);
            for (int32_t j = 7; j >= 0; --j) {
                const uint32_t at = row + static_cast<uint32_t>(i + j);
                const uint32_t digit = load<uint8_t>(load<uint32_t>(frame[4]) + static_cast<uint32_t>(j));
                const uint32_t factor = load<uint8_t>(b + static_cast<uint32_t>(i));
                store<uint16_t>(halfword, static_cast<uint16_t>(load<uint8_t>(at + 1)));
                store<uint16_t>(halfword, static_cast<uint16_t>(load<uint16_t>(halfword) + digit * factor));
                call_game(kPutHalfword, at, halfword);
                if (j > 0) loop_back_edge(0x0C0454E0);
            }
            if (i == 7)
                call_game(kMemcpy, product + static_cast<uint32_t>(i), row + static_cast<uint32_t>(i), 9u);
            else
                call_game(kAddBytes, product + static_cast<uint32_t>(i), row + static_cast<uint32_t>(i), 9u);
        }
        if (i > 0) loop_back_edge(0x0C0454C8);
    }
}

// mult64: *exponent += exponentAdd, then a = a * b for 8-byte numbers: the 16-byte product is normalised (shifted
// left a bit unless its top bit is set, else the exponent goes up by one), rounded at bit 66 and cut to 9 bytes
// (the last one to its top 3 bits), and copied back over a.
void mult64(uint32_t exponent, uint32_t a, int32_t exponentAdd, uint32_t b) {
    constexpr uint32_t kFrameBytes = 36;   // r14, r13, pr, then a, b and the 16-byte product
    GuestFrame frame(kFrameBytes);
    const uint32_t product = frame[8];
    store<uint32_t>(frame[0], a);
    store<uint32_t>(frame[4], b);
    store<uint16_t>(exponent, static_cast<uint16_t>(static_cast<uint32_t>(exponentAdd) +
                                                    static_cast<uint32_t>(load<int16_t>(exponent))));
    call_game(kMult, load<uint32_t>(frame[0]), load<uint32_t>(frame[4]), product);
    if (load<uint8_t>(product) & 0x80)
        store<uint16_t>(exponent, static_cast<uint16_t>(load<int16_t>(exponent) + 1));
    else
        call_game(kLsft, product, 16u);
    call_game(kRoundAtBit, product, 16u, 66u);
    store<uint8_t>(product + 8, static_cast<uint8_t>(load<int8_t>(product + 8) & 0xE0));
    call_game(kMemcpy, load<uint32_t>(frame[0]), product, 9u);
}

// math_format_memcpy_jump: copies the 8-byte entry `n` of the powers-of-ten table (0C12ACF0) to `dst` (a tail call
// of memcpy, whose result it returns).
uint32_t copy_pow10_entry(uint32_t n, uint32_t dst) {
    return tail_call_game<uint32_t>(kMemcpy, dst, kPow10Table + n * 8, 8u);
}

// pow10: 10^n as an 8-byte mantissa at `out` and a binary exponent at *exponent: the table entry with its leading
// zero bytes and bits shifted out (lsfts), the exponent starting at n + 63 and lowered by 8 per byte and 1 per bit.
void pow10(uint32_t n, uint32_t exponent, uint32_t out) {
    constexpr uint32_t kFrameBytes = 36;   // r14..r11, pr, then out, the length and the 8-byte entry
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], out);
    store<uint16_t>(exponent, static_cast<uint16_t>(n + 63));
    call_game(kPow10Entry, n, frame[8]);
    call_game(kMemset, load<uint32_t>(frame[0]), 0u, 8u);
    uint32_t skipped = 0, bits = 0;
    uint32_t p = frame[8];
    while (load<int8_t>(p) == 0) {
        loop_back_edge(0x0C04559A);
        const int16_t e = load<int16_t>(exponent);
        ++skipped;
        ++p;
        store<uint16_t>(exponent, static_cast<uint16_t>(e - 8));
    }
    uint32_t mask = 128;
    while ((load<uint8_t>(p) & (mask & 0xFF)) == 0) {
        loop_back_edge(0x0C0455B0);
        ++bits;
        mask = (mask & 0xFF) >> 1;
    }
    store<uint32_t>(frame[4], 8 - skipped);
    call_game(kLsfts, p, 8 - skipped, bits);
    store<uint16_t>(exponent, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(exponent)) - bits));
    call_game(kMemcpy, load<uint32_t>(frame[0]), p, load<uint32_t>(frame[4]));
}

// unpack: splits the double in fr4 (high word) and fr5 (low word) into a sign byte (*sign = -1 or 1), the biased
// exponent (*exponent, the 11-bit field) and a 7-byte mantissa at `mantissa` with the implicit 1 in its top bit
// (normal numbers); a denormal's mantissa is shifted up until its top bit is set, lowering the exponent from 1. The
// two words go through the frame and are cut into bytes with math_unpack_leaf_13. The original clears FPSCR.PR/SZ
// before each call; its caller (math_format_decimal_core) has already cleared them and no callee sets them, so the
// rewrite leaves FPSCR alone.
void unpack(uint32_t sign, uint32_t exponent, uint32_t mantissa, float high, float low) {
    constexpr uint32_t kFrameBytes = 32;   // r14..r11, pr, then a word of bytes and the double (low word first)
    GuestFrame frame(kFrameBytes);
    const uint32_t bytes = frame[0], lowWord = frame[4], highWord = frame[8], top = frame[10];
    store<uint32_t>(lowWord, float_bits(low));
    store<uint32_t>(highWord, float_bits(high));
    constexpr uint32_t kSignBit = 0x8000, kExponentBits = 0x7FF0;
    store<uint8_t>(sign, (load<uint16_t>(top) & kSignBit) == kSignBit ? uint8_t{0xFF} : uint8_t{1});
    store<uint16_t>(exponent, load<uint16_t>(top));
    store<uint16_t>(exponent, static_cast<uint16_t>(
                                  op_shad(static_cast<uint32_t>(load<int16_t>(exponent)) & kExponentBits, 0u - 4)));
    call_game(kPutWord, bytes, highWord);
    call_game(kMemcpy, mantissa, bytes + 1, 3u);
    call_game(kPutWord, bytes, lowWord);
    call_game(kMemcpy, mantissa + 3, bytes, 4u);
    call_game(kLsfts, mantissa, 7u, 3u);
    if (load<int16_t>(exponent) > 0) {
        store<uint8_t>(mantissa, static_cast<uint8_t>(load<int8_t>(mantissa) | 0x80));
        return;
    }
    store<uint16_t>(exponent, static_cast<uint16_t>(load<int16_t>(exponent) + 1));
    store<uint8_t>(mantissa, static_cast<uint8_t>(load<int8_t>(mantissa) & 0x7F));
    while ((load<uint8_t>(mantissa) & 0x80) == 0) {
        loop_back_edge(0x0C044E1C);
        call_game(kLsfts, mantissa, 7u, 1u);
        store<uint16_t>(exponent, static_cast<uint16_t>(load<int16_t>(exponent) - 1));
    }
}

// math_scaled_step: rounds the decimal digit string `digits` (ASCII) at position `count`: when that digit is above
// '4' it becomes '0' and the digit before it goes up by one, carrying ('9' + 1 becomes '0') towards the front; the
// first digit takes the last carry without a check.
void round_decimal_digits(uint32_t digits, uint32_t count) {
    GuestFrame frame(4);   // a word for the digit's address
    const uint32_t at = count + digits;
    if (load<int8_t>(at) <= '4') return;
    uint32_t p = count - 1 + digits;
    store<uint8_t>(at, '0');
    store<uint8_t>(p, static_cast<uint8_t>(load<int8_t>(p) + 1));
    for (; p > digits; --p) {
        if (load<int8_t>(p) > '9') {
            store<uint8_t>(p, static_cast<uint8_t>(load<int8_t>(p) - 10));
            store<uint8_t>(p - 1, static_cast<uint8_t>(load<int8_t>(p - 1) + 1));
        }
        if (p - 1 > digits) loop_back_edge(0x0C04426A);
    }
    const uint32_t second = digits + 1;
    if (load<int8_t>(second) > '9') {
        store<uint8_t>(second, static_cast<uint8_t>(load<int8_t>(second) - 10));
        store<uint8_t>(digits, static_cast<uint8_t>(load<int8_t>(digits) + 1));
    }
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C044D24, memcmp, game::libc::memcmp)
VS2_GAME_FUNCTION(0x0C044E60, memcmp_alt, game::libc::memcmp_alt)
VS2_GAME_FUNCTION(0x0C044CAC, sub, game::libc::sub)
VS2_GAME_FUNCTION(0x0C045600, rsft, game::libc::rsft)
VS2_GAME_FUNCTION(0x0C044C54, rsfts, game::libc::rsfts)
VS2_GAME_FUNCTION(0x0C04564C, math_mult_leaf_14, game::libc::put_halfword_big_endian)
VS2_GAME_FUNCTION(0x0C045174, math_unpack_leaf_13, game::libc::put_word_big_endian)
VS2_GAME_FUNCTION(0x0C045454, math_mult_divide_30, game::libc::add_bytes)
VS2_GAME_FUNCTION(0x0C0453D0, math_mult64_divide_54, game::libc::round_at_bit)
VS2_GAME_FUNCTION(0x0C04549C, mult, game::libc::mult)
VS2_GAME_FUNCTION(0x0C045104, mult64, game::libc::mult64)
VS2_GAME_FUNCTION(0x0C044C30, math_format_memcpy_jump, game::libc::copy_pow10_entry)
VS2_GAME_FUNCTION(0x0C045568, pow10, game::libc::pow10)
VS2_GAME_FUNCTION(0x0C044D58, unpack, game::libc::unpack)
VS2_GAME_FUNCTION(0x0C044242, math_scaled_step, game::libc::round_decimal_digits)
