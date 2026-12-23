// Functions of src/game/libc that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// decimal_digits.cpp
namespace vs2::game::libc {
void round_decimal_digits(uint32_t digits, uint32_t count);
uint32_t copy_pow10_entry(uint32_t n, uint32_t dst);
void rsfts(uint32_t bytes, int32_t count, uint32_t bits);
int32_t sub(uint32_t allowNegative, uint32_t a, uint32_t b, uint32_t count);
int32_t memcmp(uint32_t a, uint32_t b, uint32_t count);
void unpack(uint32_t sign, uint32_t exponent, uint32_t mantissa, float high, float low);
int32_t memcmp_alt(uint32_t a, uint32_t b, uint32_t count);
void mult64(uint32_t exponent, uint32_t a, int32_t exponentAdd, uint32_t b);
void put_word_big_endian(uint32_t dst, uint32_t word);
void round_at_bit(uint32_t bytes, uint32_t count, int32_t bit);
void add_bytes(uint32_t dst, uint32_t src, uint32_t count);
void mult(uint32_t a, uint32_t b, uint32_t product);
void pow10(uint32_t n, uint32_t exponent, uint32_t out);
uint32_t rsft(uint32_t bytes, int32_t count);
void put_halfword_big_endian(uint32_t dst, uint32_t halfword);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C044242, game::libc::round_decimal_digits> math_scaled_step{};
inline constexpr GameFunction<0x0C044C30, game::libc::copy_pow10_entry> math_format_memcpy_jump{};
inline constexpr GameFunction<0x0C044C54, game::libc::rsfts> rsfts{};
inline constexpr GameFunction<0x0C044CAC, game::libc::sub> sub{};
inline constexpr GameFunction<0x0C044D24, game::libc::memcmp> memcmp{};
inline constexpr GameFunction<0x0C044D58, game::libc::unpack> unpack{};
inline constexpr GameFunction<0x0C044E60, game::libc::memcmp_alt> memcmp_alt{};
inline constexpr GameFunction<0x0C045104, game::libc::mult64> mult64{};
inline constexpr GameFunction<0x0C045174, game::libc::put_word_big_endian> math_unpack_leaf_13{};
inline constexpr GameFunction<0x0C0453D0, game::libc::round_at_bit> math_mult64_divide_54{};
inline constexpr GameFunction<0x0C045454, game::libc::add_bytes> math_mult_divide_30{};
inline constexpr GameFunction<0x0C04549C, game::libc::mult> mult{};
inline constexpr GameFunction<0x0C045568, game::libc::pow10> pow10{};
inline constexpr GameFunction<0x0C045600, game::libc::rsft> rsft{};
inline constexpr GameFunction<0x0C04564C, game::libc::put_halfword_big_endian> math_mult_leaf_14{};
}  // namespace vs2::game::call

// memory.cpp
namespace vs2::game::libc {
uint32_t memset(uint32_t dst, uint8_t value, uint32_t count);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03CE68, game::libc::memset> mem_set_bytes{};
}  // namespace vs2::game::call

// number_format.cpp
namespace vs2::game::libc {
uint32_t printf_emit(uint32_t source, int32_t count, uint32_t stream);
void its(uint32_t value, uint32_t out, int32_t digits);
int32_t format_decimal(int32_t digits, uint32_t out, uint32_t exponentOut, uint32_t signOut, float high, float low);
uint32_t bytes_all_zero(uint32_t bytes, int32_t count);
uint32_t calcnpw(uint32_t exponent, uint32_t mantissa, int32_t power, uint32_t out);
void lsfts(uint32_t number, uint32_t bytes, uint32_t bits);
uint32_t divide_numbers(uint32_t exponent, uint32_t mantissa, uint32_t otherExponent, uint32_t other);
uint32_t lsft(uint32_t number, uint32_t bytes);
uint32_t power_of_ten(int32_t power, uint32_t exponentOut, uint32_t mantissaOut);
uint32_t round_number_at_bit(uint32_t number, int32_t bit);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C043522, game::libc::printf_emit> math_copy_result_words{};
inline constexpr GameFunction<0x0C0442BC, game::libc::its> its{};
inline constexpr GameFunction<0x0C0443EC, game::libc::format_decimal> math_format_decimal_core{};
inline constexpr GameFunction<0x0C0447DC, game::libc::bytes_all_zero> math_format_leaf_12{};
inline constexpr GameFunction<0x0C0447FC, game::libc::calcnpw> calcnpw{};
inline constexpr GameFunction<0x0C044BE4, game::libc::lsfts> lsfts{};
inline constexpr GameFunction<0x0C044EE4, game::libc::divide_numbers> math_calcnpw_shift_172{};
inline constexpr GameFunction<0x0C0450BC, game::libc::lsft> lsft{};
inline constexpr GameFunction<0x0C045190, game::libc::power_of_ten> math_calcnpw_mult_132{};
inline constexpr GameFunction<0x0C0452E4, game::libc::round_number_at_bit> math_calcnpw_divide_102{};
}  // namespace vs2::game::call

// printf_convert.cpp
namespace vs2::game::libc {
void printf_convert_float(uint32_t argumentPointer, uint32_t out, int32_t conversion, uint32_t spec);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C043B44, game::libc::printf_convert_float> math_divmod_scaled_core{};
}  // namespace vs2::game::call

// printf_core.cpp
namespace vs2::game::libc {
int32_t printf_core(uint32_t mode, uint32_t callback, uint32_t target, uint32_t format, uint32_t arguments);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C042BD8, game::libc::printf_core> math_divide_wide_core{};
}  // namespace vs2::game::call

// printf_integer.cpp
namespace vs2::game::libc {
void format_integer(uint32_t value, uint32_t out, uint32_t conversion, uint32_t spec);
void sink_terminate(uint32_t sink);
uint32_t sink_error(uint32_t sink);
uint32_t string_length(uint32_t text);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C043318, game::libc::format_integer> math_unsigned_divmod_helper{};
inline constexpr GameFunction<0x0C04357A, game::libc::sink_terminate> math_store_byte_field{};
inline constexpr GameFunction<0x0C04358A, game::libc::sink_error> math_load_byte_field{};
inline constexpr GameFunction<0x0C0442AC, game::libc::string_length> math_zero_return{};
}  // namespace vs2::game::call
