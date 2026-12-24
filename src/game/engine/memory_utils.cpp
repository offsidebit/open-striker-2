// Byte and word block helpers: compare, fill, copy and bit scanning over guest memory.
#include <cstdint>
#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
// 1 if the first `count` bytes are equal, else 0.
int bytes_equal(uint32_t a, uint32_t b, int32_t count) {
    for (; count > 0; --count, ++a, ++b) {
        const int8_t from_b = bus::load<int8_t>(b);
        const int8_t from_a = bus::load<int8_t>(a);
        if (from_a != from_b) return 0;
    }
    return 1;
}

// Fills `count` bytes with 0xFF.
void fill_ff_bytes(uint32_t address, int32_t count) {
    for (; count > 0; --count, ++address) bus::store<uint8_t>(address, 0xFF);
}

// Number of leading zero bits of the byte stream (most significant bit of
// each byte first), scanning up to count * 64 bytes. Returns the number of
// bits scanned if no set bit is found.
int count_leading_zero_bits(uint32_t address, int32_t count) {
    int bits = 0;
    for (int32_t remaining = static_cast<int32_t>(static_cast<uint32_t>(count) << 6); remaining > 0; --remaining) {
        const uint32_t byte = bus::load<uint8_t>(address++);
        for (int bit = 0; bit < 8; ++bit, ++bits) {
            if (((byte << bit) & 0x80) != 0) return bits;
        }
    }
    return bits;
}

// Copies `bytes` / 4 words. Like the original it runs the loop once before
// testing the count, so a count under 4 would wrap; callers pass whole words.
void copy_words(uint32_t destination, uint32_t source, uint32_t bytes) {
    uint32_t words = bytes >> 2;
    do {
        const uint32_t word = bus::load<uint32_t>(source);
        source += 4;
        bus::store<uint32_t>(destination, word);
        destination += 4;
    } while (--words != 0);
}

uint32_t read_u16_at_offset(uint32_t base, uint32_t offset) { return bus::load<uint16_t>(base + offset); }

void write_u16_at_offset(uint32_t base, uint32_t offset, uint32_t value) {
    bus::store<uint16_t>(base + offset, static_cast<uint16_t>(value));
}

// Fills `byte_count` bytes from `destination` with the word `value` (whole
// words first, then the low byte of the value for the 0-3 leftover bytes).
// Returns the address just past the filled area.
uint32_t fill_words_then_bytes(uint32_t destination, uint32_t value, uint32_t byte_count) {
    for (uint32_t words = byte_count >> 2; words != 0; --words, destination += 4) {
        bus::store<uint32_t>(destination, value);
    }
    for (uint32_t tail = byte_count & 3; tail != 0; --tail, ++destination) {
        bus::store<uint8_t>(destination, static_cast<uint8_t>(value));
    }
    return destination;
}

// Copies three halfwords.
void copy_three_halfwords(uint32_t destination, uint32_t source) {
    for (uint32_t offset = 0; offset < 6; offset += 2) {
        bus::store<uint16_t>(destination + offset, bus::load<uint16_t>(source + offset));
    }
}

// Fills 384 words with 0 (flag low byte zero) or 0x0F0F0F0F.
void fill_384_words(uint32_t destination, uint32_t flag) {
    const uint32_t value = (flag & 0xFF) == 0 ? 0 : 0x0F0F0F0F;
    for (int i = 0; i < 384; ++i, destination += 4) bus::store<uint32_t>(destination, value);
}

// Copies byte_count / 4 words, then for each leftover byte reads one more
// whole source word and stores its low byte (so the source can be read up to
// 12 bytes past byte_count). Returns the end of the destination.
uint32_t copy_words_then_low_bytes(uint32_t destination, uint32_t source, uint32_t byte_count) {
    for (uint32_t words = byte_count >> 2; words != 0; --words, source += 4, destination += 4) {
        bus::store<uint32_t>(destination, bus::load<uint32_t>(source));
    }
    for (uint32_t tail = byte_count & 3; tail != 0; --tail, source += 4, ++destination) {
        bus::store<uint8_t>(destination, static_cast<uint8_t>(bus::load<uint32_t>(source)));
    }
    return destination;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F404, util_compare_bytes_thunk, game::engine::bytes_equal)
VS2_GAME_FUNCTION(0x0C03F440, util_copy_bytes_thunk, game::engine::copy_bytes)
VS2_GAME_FUNCTION(0x0C03F454, util_fill_ff_bytes, game::engine::fill_ff_bytes)
VS2_GAME_FUNCTION(0x0C03F468, util_count_leading_zero_bits, game::engine::count_leading_zero_bits)
VS2_GAME_FUNCTION(0x0C052618, util_copy_words_aligned, game::engine::copy_words)
VS2_GAME_FUNCTION(0x0C052632, util_read_u16_offset, game::engine::read_u16_at_offset)
VS2_GAME_FUNCTION(0x0C052642, util_write_u16_offset, game::engine::write_u16_at_offset)
VS2_GAME_FUNCTION(0x0C10CD8E, mem_fill_u32, game::engine::fill_words_then_bytes)
VS2_GAME_FUNCTION(0x0C09C752, util_copy_short3, game::engine::copy_three_halfwords)
VS2_GAME_FUNCTION(0x0C10CA66, util_fill_words_384, game::engine::fill_384_words)
VS2_GAME_FUNCTION(0x0C10CDD0, mem_copy_words_then_low_bytes, game::engine::copy_words_then_low_bytes)
