// String helpers of the disc directory code (engine/disc_directory.cpp, engine/directory.cpp): a counted
// case-insensitive comparison, an exact comparison, and the length of a path component (strcspn).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kToUpper = 0x0C03036C;   // str_toupper_char(c)

}  // namespace

// str_equal_ignore_case_counted: 1 when the first `count` characters of `a` and `b` match after str_toupper_char
// (or both strings end together before that), else 0. A count <= 0 matches.
int32_t names_equal_ignore_case(uint32_t a, uint32_t b, int32_t count) {
    GuestFrame frame(20);   // r14, r13, r12, r8, pr
    while (count > 0) {
        if (load<int8_t>(a) == 0) {
            if (load<int8_t>(b) == 0) break;
            return 0;
        }
        const int8_t left = static_cast<int8_t>(call_game<uint32_t>(kToUpper, static_cast<uint32_t>(load<int8_t>(a++))));
        const int8_t right = static_cast<int8_t>(call_game<uint32_t>(kToUpper, static_cast<uint32_t>(load<int8_t>(b++))));
        if (left != right) return 0;
        if (--count > 0) loop_back_edge(0x0C0303AC);
    }
    return 1;
}

// str_equal_checked_first: 1 when the NUL-terminated strings `a` and `b` are equal, else 0. The walk stops at the
// end of `a`; `b` must end there too.
int32_t names_equal(uint32_t a, uint32_t b) {
    while (load<int8_t>(a) != 0) {
        loop_back_edge(0x0C0303E8);
        const int8_t right = load<int8_t>(b++);
        const int8_t left = load<int8_t>(a++);
        if (left != right) return 0;
    }
    return load<int8_t>(b) == 0 ? 1 : 0;
}

// str_equal_bytes_tail: the number of leading characters of `text` that are not in the NUL-terminated set
// `separators` (strcspn).
uint32_t span_without(uint32_t text, uint32_t separators) {
    uint32_t length = 0;
    while (load<int8_t>(text) != 0) {
        loop_back_edge(0x0C030444);
        for (uint32_t s = separators; load<int8_t>(s) != 0; ++s) {
            loop_back_edge(0x0C030448);
            if (load<int8_t>(text) == load<int8_t>(s)) return length;
        }
        ++length;
        ++text;
    }
    return length;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C030398, str_equal_ignore_case_counted, game::engine::names_equal_ignore_case)
VS2_GAME_FUNCTION(0x0C0303E4, str_equal_checked_first, game::engine::names_equal)
VS2_GAME_FUNCTION(0x0C030440, str_equal_bytes_tail, game::engine::span_without)
