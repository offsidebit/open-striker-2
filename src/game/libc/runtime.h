// Native equivalents of the SH-4 compiler's runtime helpers.
//
// The game's compiler calls a few private helpers with register conventions
// call_game cannot express: math_mod_int (0C122400) and math_div_int
// (0C122420) take their operands in r0/r1, the bitfield extracts (0C02F998,
// 0C02F9B0) and the bitfield store (0C02F92C) take r0..r2. All of them are leaves that only touch scratch
// registers, so rewrites compute the same values here, bit for bit: the
// division goes through single floats and truncates, exactly like the
// originals.
#pragma once
#include <cstdint>

#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game {

// math_div_int: value / divisor.
inline int32_t game_div(int32_t value, int32_t divisor) {
    return static_cast<int32_t>(op_ftrc(static_cast<float>(value) / static_cast<float>(divisor)));
}

// math_mod_int: value - divisor * (value / divisor), the product also through floats.
inline int32_t game_mod(int32_t value, int32_t divisor) {
    const float quotient = static_cast<float>(game_div(value, divisor));
    const uint32_t product = op_ftrc(static_cast<float>(divisor) * quotient);
    return static_cast<int32_t>(static_cast<uint32_t>(value) - product);
}

// shld: a left shift by `amount` when it is non-negative, otherwise a logical
// right shift by its negation (a whole-word shift giving 0), counts mod 32.
inline uint32_t logical_shift(uint32_t value, uint32_t amount) {
    const uint32_t count = amount & 0x1F;
    if (static_cast<int32_t>(amount) >= 0) return value << count;
    return count == 0 ? 0 : value >> (32 - count);
}

// math_bitfield_extract_u32 (0C02F998) and math_bitfield_extract_s16
// (0C02F9B0): `packed` holds the field's offset in bits 8..15 and its width in
// bits 0..7. The word is shifted left past the bits above the field, then
// logically right by 32 - width. The 16-bit form loads its halfword
// sign-extended and shifts 16 further, so the field is still taken from the
// top - the result is never negative despite the name.
inline uint32_t bitfield_extract_u32(uint32_t address, uint32_t packed) {
    const uint32_t value = logical_shift(load<uint32_t>(address), (packed >> 8) & 0xFF);
    return logical_shift(value, (packed & 0xFF) - 32);
}

inline uint32_t bitfield_extract_s16(uint32_t address, uint32_t packed) {
    const uint32_t halfword = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
    const uint32_t value = logical_shift(halfword, ((packed >> 8) & 0xFF) + 16);
    return logical_shift(value, (packed & 0xFF) - 32);
}

// bfswu (0C02F92C, Katana SDK): stores the low `width` bits of `value` into the
// bitfield of the halfword at `address` described by `packed` (as above),
// keeping the other bits. Its operands are in r0/r1/r2 like the extractors'; it
// saves every register it uses but r0.
inline void bitfield_store_u16(uint32_t address, uint32_t packed, uint32_t value) {
    const uint32_t width = packed & 0xFF;
    const uint32_t offset = ((packed >> 8) & 0xFF) + 16;
    const uint32_t old = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
    const uint32_t up = 32 - width;
    const uint32_t field = logical_shift(logical_shift(old, offset) ^ logical_shift(value, up), 0 - up);
    store<uint16_t>(address, static_cast<uint16_t>(logical_shift(field, up - offset) ^ old));
}

// The compiler's struct-assignment helpers rt_struct_copy_a/_b (0C02FB2C / 0C02FB38, the entries for an even and an
// odd word count into one unrolled ladder): `bytes` / 4 words copied from `source` to `destination`, highest word
// first, each load issued before the store of the word above it - so an overlapping copy behaves as the original's.
// The ladder loads the words alternately into r0 and r3 (r3 is restored on return), so r0 ends holding the word it
// loaded from offset 4, which this returns (for a copy of at least two words).
inline uint32_t copy_struct_words(uint32_t destination, uint32_t source, uint32_t bytes) {
    uint32_t offset = bytes - 4;
    uint32_t pending = load<uint32_t>(source + offset);
    uint32_t secondWord = pending;
    while (offset != 0) {
        const uint32_t next = load<uint32_t>(source + offset - 4);
        if (offset == 8) secondWord = next;
        store<uint32_t>(destination + offset, pending);
        pending = next;
        offset -= 4;
    }
    store<uint32_t>(destination, pending);
    return secondWord;
}

// The unsigned division ladder shared by rt_unsigned_div and rt_unsigned_mod: div0u, then 32 rounds of rotcl + div1
// on the CPU's M, Q and T bits, as the originals run it - so the status register is left exactly as they leave it
// (callers' SR is compared by the rewrite checker). Returns the partial quotient register (r1) and the remainder
// register (r3) before the final corrections.
struct DivisionLadder {
    uint32_t quotientBits, remainder;
};

inline DivisionLadder unsigned_division_ladder(uint32_t dividend, uint32_t divisor) {
    Sh4Ctx* c = &g_cpu;
    c->m = c->q = c->t = 0;   // div0u
    uint32_t quotient = dividend, remainder = 0;
    for (int step = 0; step < 32; ++step) {
        const uint32_t carry = quotient >> 31;   // rotcl: the next dividend bit out, the last quotient bit in
        quotient = (quotient << 1) | c->t;
        c->t = carry;
        op_div1(c, remainder, divisor);
    }
    return {quotient, remainder};
}

// rt_unsigned_div (0C02F9CC): dividend / divisor for unsigned words (operands in r1 and r0): the ladder and a last
// rotcl give the exact unsigned quotient. A zero divisor stores error 1102 in the game's error word and gives 0.
inline uint32_t game_udiv(uint32_t dividend, uint32_t divisor) {
    constexpr uint32_t kErrorWord = 0x0C1BEFC4, kDivideByZero = 1102;
    if (divisor == 0) {
        g_cpu.t = 1;   // tst r0,r0
        store<uint32_t>(kErrorWord, kDivideByZero);
        return 0;
    }
    g_cpu.t = 0;
    const DivisionLadder ladder = unsigned_division_ladder(dividend, divisor);
    const uint32_t carry = ladder.quotientBits >> 31;   // the final rotcl
    const uint32_t quotient = (ladder.quotientBits << 1) | g_cpu.t;
    g_cpu.t = carry;
    return quotient;
}

// rt_unsigned_mod (0C02FA74): dividend % divisor for unsigned words (operands in r1 and r0): the ladder's remainder,
// corrected by the divisor when the last step left T clear. A zero divisor stores error 1102 and gives 0.
inline uint32_t game_umod(uint32_t dividend, uint32_t divisor) {
    constexpr uint32_t kErrorWord = 0x0C1BEFC4, kDivideByZero = 1102;
    if (divisor == 0) {
        g_cpu.t = 1;   // tst r0,r0
        store<uint32_t>(kErrorWord, kDivideByZero);
        return 0;
    }
    const DivisionLadder ladder = unsigned_division_ladder(dividend, divisor);
    return g_cpu.t ? ladder.remainder : ladder.remainder + divisor;
}

// mem_copy_words_unrolled (0C02FBD0): `bytes` (a multiple of 4) copied from `source` to `destination` a word at a
// time. Up to 64 bytes it jumps into an unrolled ladder that copies from the last word down to the first; longer
// copies run a loop from the first word up that loads one word past the end before it stops. Both orders are kept, so
// an overlapping copy behaves as the original's. Returns the last word loaded (what it leaves in r0).
inline uint32_t copy_words_unrolled(uint32_t destination, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kLadderBytes = 64;
    uint32_t word = bytes;   // r0 holds the count when nothing is copied
    if (bytes <= kLadderBytes) {
        for (uint32_t offset = bytes; offset != 0;) {
            offset -= 4;
            word = load<uint32_t>(source + offset);
            store<uint32_t>(destination + offset, word);
        }
        return word;
    }
    for (uint32_t offset = 0;; offset += 4) {
        word = load<uint32_t>(source + offset);
        if (offset + 4 > bytes) return word;   // the extra word past the end is loaded, never stored
        store<uint32_t>(destination + offset, word);
    }
}

// slow_mvn (0C02FC90, Katana SDK): `count` bytes copied from `source` to `destination`, first to last. Returns what it
// leaves in r0: the last byte loaded, sign-extended, or the count (0) when there is nothing to copy.
inline uint32_t copy_bytes(uint32_t destination, uint32_t source, uint32_t count) {
    uint32_t last = count;
    for (uint32_t i = 0; i < count; ++i) {
        last = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(source + i)));
        store<uint8_t>(destination + i, static_cast<uint8_t>(last));
    }
    return last;
}

// math_bitfield_extract_s32 (0C02F980): the signed field of the word at `address` (`packed` as above): shifted left
// past the bits above the field, then arithmetically right by 32 - width.
inline int32_t bitfield_extract_s32(uint32_t address, uint32_t packed) {
    const uint32_t width = packed & 0xFF, offset = (packed >> 8) & 0xFF;
    return static_cast<int32_t>(op_shad(op_shld(load<uint32_t>(address), offset), width - 32));
}

// bfslu (0C02F8F4) and bfsls (0C02F8BC), Katana SDK: store the low `width` bits of `value` into the field of the word at
// `address` (`packed` as above), keeping the other bits. Both store the same word; they differ only in what they
// leave in r0 - the stored field zero-extended (bfslu) or sign-extended (bfsls) - which these return.
inline uint32_t bitfield_store_word(uint32_t address, uint32_t packed, uint32_t value, bool signExtendResult) {
    const uint32_t width = packed & 0xFF, offset = (packed >> 8) & 0xFF;
    const uint32_t up = 32 - width;
    const uint32_t old = load<uint32_t>(address);
    const uint32_t raised = op_shld(value, up);
    const uint32_t field = op_shld(op_shld(old, offset) ^ raised, 0 - up);
    const uint32_t result = signExtendResult ? op_shad(raised, 0 - up) : op_shld(raised, 0 - up);
    store<uint32_t>(address, op_shld(field, up - offset) ^ old);
    return result;
}

inline uint32_t bitfield_store_u32(uint32_t address, uint32_t packed, uint32_t value) {
    return bitfield_store_word(address, packed, value, false);
}

inline int32_t bitfield_store_s32(uint32_t address, uint32_t packed, uint32_t value) {
    return static_cast<int32_t>(bitfield_store_word(address, packed, value, true));
}

// math_bitfield_extract_u8 (0C02F964): the byte form of the extractors above - the byte is loaded sign-extended and
// shifted 24 further, so the field is taken from the top and the result is never negative.
inline uint32_t bitfield_extract_u8(uint32_t address, uint32_t packed) {
    const uint32_t byte = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
    return op_shld(op_shld(byte, ((packed >> 8) & 0xFF) + 24), (packed & 0xFF) - 32);
}

// bfsbu (0C02F884, Katana SDK): the byte form of bfswu - stores the low `width` bits of `value` into the field of the
// byte at `address` (`packed` as above), keeping the other bits. Returns what the original leaves in r0: the low
// `width` bits of the value.
inline uint32_t bitfield_store_u8(uint32_t address, uint32_t packed, uint32_t value) {
    const uint32_t width = packed & 0xFF;
    const uint32_t offset = ((packed >> 8) & 0xFF) + 24;
    const uint32_t old = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
    const uint32_t up = 32 - width;
    const uint32_t raised = op_shld(value, up);
    const uint32_t field = op_shld(op_shld(old, offset) ^ raised, 0 - up);
    store<uint8_t>(address, static_cast<uint8_t>(op_shld(field, up - offset) ^ old));
    return op_shld(raised, 0 - up);
}

// The compiler's signed 16-bit division helper (0C044E94, the one libsh4nlfzn's calcnpw uses): `dividend` / `divisor`
// with both cut to 16 bits and sign-extended, through div0s and sixteen div1 steps on the CPU's M, Q and T bits (left
// as the original leaves them). A zero divisor stores error 1102 in the C library's error word and gives 0.
// `ladder` receives the dividend register (r1) as the original leaves it (1102 for a zero divisor).
inline uint32_t signed_divide_16(uint32_t dividend, uint32_t divisor, uint32_t& ladder) {
    constexpr uint32_t kErrorWord = 0x0C1BEFC4, kDivideByZero = 1102;
    Sh4Ctx* c = &g_cpu;
    const uint32_t d = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(divisor)));
    c->t = d == 0;   // tst r0,r0
    if (d == 0) {
        store<uint32_t>(kErrorWord, kDivideByZero);
        ladder = kDivideByZero;
        return 0;
    }
    uint32_t r1 = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(dividend)));
    c->q = r1 >> 31;   // div0s r2(=0),r1
    c->m = 0;
    c->t = c->q ^ c->m;
    {   // subc r2(=0),r1
        const uint32_t before = r1;
        r1 = before - c->t;
        c->t = before < r1;
    }
    const uint32_t shifted = d << 16;   // shll16 r0
    c->q = r1 >> 31;                    // div0s r0,r1
    c->m = shifted >> 31;
    c->t = c->q ^ c->m;
    for (int step = 0; step < 16; ++step) op_div1(c, r1, shifted);
    ladder = r1;
    uint32_t r0 = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(r1)));   // exts.w r1,r0
    const uint32_t carry = r0 >> 31;   // rotcl r0
    r0 = (r0 << 1) | c->t;
    c->t = carry;
    const uint32_t sum = r0 + c->t;    // addc r2(=0),r0
    c->t = sum < r0;
    return sum;
}

}  // namespace vs2::game
