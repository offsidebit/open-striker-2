// The plain-convention string copy the memory-card code calls. The C library's own strcpy (str_copy_aligned,
// destination and source in r0/r1) stays generated; copy_string below computes the same copy natively.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kWordBytes = 4;

bool has_zero_byte(uint32_t word) {
    return (word & 0xFF) == 0 || (word & 0xFF00) == 0 || (word & 0xFF0000) == 0 || (word & 0xFF000000) == 0;
}

// Copies the terminated string at `source` to `destination`, terminator included. When both addresses are word
// aligned it moves whole words - each one loaded before the previous one is stored - until a word holds the
// terminator, then finishes that word byte by byte (its fourth byte is copied without a test). Otherwise it copies
// byte by byte. Returns the address just past the source's terminator, as the library leaves it.
uint32_t copy_string(uint32_t destination, uint32_t source) {
    uint32_t to = destination, from = source;
    if (((destination | source) & 3) == 0) {
        uint32_t word = load<uint32_t>(from);
        from += kWordBytes;
        while (!has_zero_byte(word)) {
            const uint32_t next = load<uint32_t>(from);
            from += kWordBytes;
            store<uint32_t>(to, word);
            to += kWordBytes;
            word = next;
        }
        from -= kWordBytes;
        for (uint32_t i = 0; i < kWordBytes; ++i) {
            const uint8_t byte = load<uint8_t>(from++);
            store<uint8_t>(to + i, byte);
            if (byte == 0 && i + 1 < kWordBytes) break;
        }
        return from;
    }
    for (;;) {
        const uint8_t byte = load<uint8_t>(from++);
        store<uint8_t>(to++, byte);
        if (byte == 0) return from;
    }
}

}  // namespace

// vmu_header_copy_str: strcpy(destination, source) for ordinary callers, returning the destination.
uint32_t strcpy(uint32_t destination, uint32_t source) {
    copy_string(destination, source);
    return destination;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02FCDC, vmu_header_copy_str, game::engine::strcpy)
