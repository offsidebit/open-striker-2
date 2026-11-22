// String helpers: bounded length, the 8-bit name hash and case-insensitive comparison.
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr int kMaxStringLength = 12;

constexpr uint32_t kNameHashStart = 218;

// Lower-case ASCII letters to upper case; other values are unchanged. The
// argument is a sign-extended byte (as the original passes it).
int32_t upper_case_byte(int32_t c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

}  // namespace

// Length of a NUL-terminated string, counting at most 12 characters.
int string_length(uint32_t string) {
    int length = 0;
    for (int i = 0; i < kMaxStringLength; ++i) {
        if (load<int8_t>(string + i) == 0) break;
        ++length;
    }
    return length;
}

// 8-bit hash of a NUL-terminated string: (218 + sum of the upper-cased
// characters) / 4, truncated to a byte.
uint32_t name_hash(uint32_t text) {
    uint32_t sum = kNameHashStart;
    for (; load<int8_t>(text) != 0; ++text) {
        sum += static_cast<uint32_t>(upper_case_byte(load<int8_t>(text))) & 0xFF;
    }
    return (sum >> 2) & 0xFF;
}

// Case-insensitive comparison of two NUL-terminated strings: 1 when equal.
int equal_ignoring_case(uint32_t a, uint32_t b) {
    while (load<int8_t>(a) != 0) {
        const int8_t x = static_cast<int8_t>(upper_case_byte(load<int8_t>(a++)));
        const int8_t y = static_cast<int8_t>(upper_case_byte(load<int8_t>(b++)));
        if (x != y) return 0;
    }
    return load<int8_t>(b) == 0 ? 1 : 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C035CF8, str_length, game::engine::string_length)
VS2_GAME_FUNCTION(0x0C030466, file_name_hash, game::engine::name_hash)
VS2_GAME_FUNCTION(0x0C030406, str_equal_bytes, game::engine::equal_ignoring_case)
