// The compiler's private runtime helpers, bound as functions of their own.
//
// Game code inlines these helpers through runtime.h, but the recompiled code
// still calls the originals in many places. Those calls do not follow the C
// calling convention: operands arrive in r0..r2 and the helpers leave values in
// registers a C function would treat as scratch. Each rewrite below therefore
// takes the whole register file and leaves every register as the original does
// (the checker compares all of them for these bindings, see abi.h): the result
// in r0, plus whatever the original's last instructions happen to leave in r1,
// the T/Q/M bits, FPUL and the float registers.
#include "abi.h"
#include "runtime.h"

namespace vs2::game::libc {
namespace {

// Operand registers of the helpers.
uint32_t& result(Sh4Ctx& cpu) { return cpu.r[0]; }
uint32_t& second_operand(Sh4Ctx& cpu) { return cpu.r[1]; }
uint32_t& address_operand(Sh4Ctx& cpu) { return cpu.r[2]; }

constexpr uint32_t kErrorWord = 0x0C1BEFC4;   // the C library's error word
constexpr uint32_t kDivideByZero = 1102;

// --- bitfields: the field descriptor (offset in bits 8..15, width in bits 0..7) is in r1, the word's address in r2 ---

void extract_signed_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_extract_s32(address_operand(cpu), second_operand(cpu));
}

void extract_unsigned_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_extract_u32(address_operand(cpu), second_operand(cpu));
}

void extract_halfword_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_extract_s16(address_operand(cpu), second_operand(cpu));
}

// The value to store is in r0, which comes back holding the stored field.
void store_signed_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_store_s32(address_operand(cpu), second_operand(cpu), result(cpu));
}

void store_unsigned_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_store_u32(address_operand(cpu), second_operand(cpu), result(cpu));
}

void extract_byte_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_extract_u8(address_operand(cpu), second_operand(cpu));
}

void store_byte_bitfield(Sh4Ctx& cpu) {
    result(cpu) = bitfield_store_u8(address_operand(cpu), second_operand(cpu), result(cpu));
}

void store_halfword_bitfield(Sh4Ctx& cpu) {
    const uint32_t value = result(cpu), packed = second_operand(cpu);
    bitfield_store_u16(address_operand(cpu), packed, value);
    const uint32_t up = 32 - (packed & 0xFF);
    result(cpu) = logical_shift(logical_shift(value, up), 0 - up);   // the low `width` bits of the value
}

// --- unsigned division: dividend in r1, divisor in r0 ---

// Leaves the quotient in both r0 and r1 (r1 is where the ladder builds it). With a zero divisor r1 holds the error
// code instead.
void unsigned_divide(Sh4Ctx& cpu) {
    const uint32_t divisor = result(cpu);
    const uint32_t quotient = game_udiv(second_operand(cpu), divisor);
    second_operand(cpu) = divisor == 0 ? kDivideByZero : quotient;
    result(cpu) = quotient;
}

// Leaves the remainder in r0 and the ladder's quotient bits in r1. With a zero divisor r1 holds the error word's
// address instead.
void unsigned_remainder(Sh4Ctx& cpu) {
    const uint32_t divisor = result(cpu);
    if (divisor == 0) {
        result(cpu) = game_umod(second_operand(cpu), divisor);
        second_operand(cpu) = kErrorWord;
        return;
    }
    const DivisionLadder ladder = unsigned_division_ladder(second_operand(cpu), divisor);
    second_operand(cpu) = ladder.quotientBits;
    result(cpu) = cpu.t ? ladder.remainder : ladder.remainder + divisor;
}

// --- signed division through single floats: dividend in r1, divisor in r0 ---

// fr1 keeps the float quotient, fr2 the divisor and FPUL the truncated quotient, which is also the result.
void float_divide(Sh4Ctx& cpu) {
    const float divisor = static_cast<float>(static_cast<int32_t>(result(cpu)));
    cpu.fr.f[1] = static_cast<float>(static_cast<int32_t>(second_operand(cpu))) / divisor;
    cpu.fr.f[2] = divisor;
    cpu.fpul = op_ftrc(cpu.fr.f[1]);
    result(cpu) = cpu.fpul;
}

// dividend - divisor * (dividend / divisor), the product also through floats: fr1 keeps the truncated quotient,
// fr2 and FPUL the product; the remainder ends up in both r0 and r1.
void float_remainder(Sh4Ctx& cpu) {
    const uint32_t dividend = second_operand(cpu);
    float_divide(cpu);
    cpu.fr.f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fr.f[2] *= cpu.fr.f[1];
    cpu.fpul = op_ftrc(cpu.fr.f[2]);
    result(cpu) = second_operand(cpu) = dividend - cpu.fpul;
}

// --- signed 16-bit division: dividend in r1, divisor in r0 (both cut to 16 bits) ---

// Leaves the quotient in r0 and the ladder's dividend register in r1 (1102 for a zero divisor); r2 is saved.
void signed_divide_halfwords(Sh4Ctx& cpu) {
    uint32_t ladder = 0;
    result(cpu) = signed_divide_16(second_operand(cpu), result(cpu), ladder);
    second_operand(cpu) = ladder;
}

// --- slow_mvn: copy r0 bytes from r2 to r1 ---

// The original walks the destination in groups of four bytes, so r1 ends advanced past every complete group (it
// saves and restores r2..r4). T is set only when there was nothing to copy (its last test is "more to copy?").
void copy_bytes_slow(Sh4Ctx& cpu) {
    const uint32_t count = result(cpu), destination = second_operand(cpu), source = address_operand(cpu);
    cpu.t = count == 0;
    if (count == 0) return;
    result(cpu) = copy_bytes(destination, source, count);
    second_operand(cpu) = destination + (count & ~3u);
}

// --- word copies: r0 bytes (a multiple of 4) from r2 to r1 ---

// rt_struct_copy_a, the entry for an even number of words: the first word it loads (the highest) goes to r0, so r0
// ends with the word from offset 4. An empty copy only loads the word below the source into r0.
void copy_struct_even_words(Sh4Ctx& cpu) {
    const uint32_t bytes = result(cpu), destination = second_operand(cpu), source = address_operand(cpu);
    result(cpu) = bytes == 0 ? load<uint32_t>(source - 4) : copy_struct_words(destination, source, bytes);
}

// rt_struct_copy_b, the entry for an odd number of words: the highest word goes to r3, so r0 ends with the word from
// offset 4 - or, for a single word, with the byte count minus 4 (0).
void copy_struct_odd_words(Sh4Ctx& cpu) {
    const uint32_t bytes = result(cpu), destination = second_operand(cpu), source = address_operand(cpu);
    const uint32_t secondWord = copy_struct_words(destination, source, bytes);
    result(cpu) = bytes == 4 ? 0 : secondWord;
}

// mem_copy_words_unrolled: up to 64 bytes it runs the unrolled ladder (T set by its size test, r1 kept); above, a
// loop that stores two words per round and advances r1 by 8 each round (it saves and restores r2).
void copy_words(Sh4Ctx& cpu) {
    constexpr uint32_t kLadderBytes = 64;
    const uint32_t bytes = result(cpu), destination = second_operand(cpu), source = address_operand(cpu);
    result(cpu) = copy_words_unrolled(destination, source, bytes);
    cpu.t = bytes <= kLadderBytes;
    if (bytes > kLadderBytes) {
        const uint32_t words = bytes / 4;
        second_operand(cpu) = destination + 8 * (words / 2);
        cpu.t = 0;   // the loop ends on a failed "more to copy?" test
    }
}

}  // namespace
}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C02F980, math_bitfield_extract_s32, game::libc::extract_signed_bitfield)
VS2_GAME_FUNCTION(0x0C02F998, math_bitfield_extract_u32, game::libc::extract_unsigned_bitfield)
VS2_GAME_FUNCTION(0x0C02F9B0, math_bitfield_extract_s16, game::libc::extract_halfword_bitfield)
VS2_GAME_FUNCTION(0x0C02F8BC, bfsls, game::libc::store_signed_bitfield)
VS2_GAME_FUNCTION(0x0C02F8F4, bfslu, game::libc::store_unsigned_bitfield)
VS2_GAME_FUNCTION(0x0C02F92C, bfswu, game::libc::store_halfword_bitfield)
VS2_GAME_FUNCTION(0x0C02F964, math_bitfield_extract_u8, game::libc::extract_byte_bitfield)
VS2_GAME_FUNCTION(0x0C02F884, bfsbu, game::libc::store_byte_bitfield)
VS2_GAME_FUNCTION(0x0C044E94, math_calcnpw_leaf_33, game::libc::signed_divide_halfwords)
VS2_GAME_FUNCTION(0x0C02F9CC, rt_unsigned_div, game::libc::unsigned_divide)
VS2_GAME_FUNCTION(0x0C02FA74, rt_unsigned_mod, game::libc::unsigned_remainder)
VS2_GAME_FUNCTION(0x0C122420, math_div_int, game::libc::float_divide)
VS2_GAME_FUNCTION(0x0C122400, math_mod_int, game::libc::float_remainder)
VS2_GAME_FUNCTION(0x0C02FC90, slow_mvn, game::libc::copy_bytes_slow)
VS2_GAME_FUNCTION(0x0C02FB2C, rt_struct_copy_a, game::libc::copy_struct_even_words)
VS2_GAME_FUNCTION(0x0C02FB38, rt_struct_copy_b, game::libc::copy_struct_odd_words)
VS2_GAME_FUNCTION(0x0C02FBD0, mem_copy_words_unrolled, game::libc::copy_words)
