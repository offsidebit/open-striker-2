// Byte/word utilities, checksum, port and interrupt setup helpers.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr int kMaxStringLength = 12;

constexpr uint32_t kPortDRegister = 0xFF800030;  // PDTRA
constexpr uint32_t kPortDMask = 0x0300;
constexpr uint32_t kWriteBlockHook = 0x0C18AB50;  // word: optional callback io_port_write_blocks calls when nonzero

constexpr uint32_t kCrcTable = 0x0C12A968;  // 256 halfwords
constexpr uint32_t kCrcInitial = 0x0000FFFF;

// Interrupt controller registers cleared at start-up (ICR, IPRA, IPRB, IPRC).
constexpr uint32_t kIcr = 0xFFD00000;
constexpr uint32_t kIpra = 0xFFD00004;
constexpr uint32_t kIprb = 0xFFD00008;
constexpr uint32_t kIprc = 0xFFD0000C;
constexpr uint32_t kRegisterPairs = 0x0C12AF10;  // {address, value} words, ended by address 0

// Handler tables: {handler, 0} pairs in two interleaved tables (A at 0x0C23A88C, B 8 bytes after it),
// 16 bytes apart, plus a zero word at 0x0C23A908.
constexpr uint32_t kTableEnd = 0x0C23A908;
constexpr uint32_t kTableA = 0x0C23A88C;
constexpr uint32_t kTableB = kTableEnd - 116;
constexpr uint32_t kTableStride = 16;
struct HandlerEntry {
    uint32_t address;
    uint32_t handler;
};
constexpr HandlerEntry kHandlerEntries[] = {
    {kTableA + 0 * kTableStride, 0x0C04A072}, {kTableB + 0 * kTableStride, 0x0C04A076},
    {kTableA + 1 * kTableStride, 0x0C04A07A}, {kTableB + 1 * kTableStride, 0x0C04A0A0},
    {kTableA + 2 * kTableStride, 0x0C04A0A4}, {kTableB + 2 * kTableStride, 0x0C04A0A8},
    {kTableA + 3 * kTableStride, 0x0C04A0AC}, {kTableB + 3 * kTableStride, 0x0C04A0B0},
    {kTableA + 4 * kTableStride, 0x0C04A0B4}, {kTableB + 4 * kTableStride, 0x0C04A0F2},
};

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

// Port D data register masked with 0x0300.
uint32_t read_port_d_masked() { return load<uint16_t>(kPortDRegister) & kPortDMask; }

// Removes the optional callback of io_port_write_blocks.
void clear_write_hook() { store<uint32_t>(kWriteBlockHook, 0); }

// 1 if the first `count` bytes are equal, else 0.
int bytes_equal(uint32_t a, uint32_t b, int32_t count) {
    for (; count > 0; --count, ++a, ++b) {
        const int8_t from_b = load<int8_t>(b);
        const int8_t from_a = load<int8_t>(a);
        if (from_a != from_b) return 0;
    }
    return 1;
}

// Fills `count` bytes with 0xFF.
void fill_ff_bytes(uint32_t address, int32_t count) {
    for (; count > 0; --count, ++address) store<uint8_t>(address, 0xFF);
}

// Number of leading zero bits of the byte stream (most significant bit of
// each byte first), scanning up to count * 64 bytes. Returns the number of
// bits scanned if no set bit is found.
int count_leading_zero_bits(uint32_t address, int32_t count) {
    int bits = 0;
    for (int32_t remaining = static_cast<int32_t>(static_cast<uint32_t>(count) << 6); remaining > 0; --remaining) {
        const uint32_t byte = load<uint8_t>(address++);
        for (int bit = 0; bit < 8; ++bit, ++bits) {
            if (((byte << bit) & 0x80) != 0) return bits;
        }
    }
    return bits;
}

// CRC-16 (table driven, MSB first, initial value 0xFFFF, result inverted).
uint32_t crc16(int32_t count, uint32_t data) {
    uint32_t crc = kCrcInitial;
    for (; count > 0; --count) {
        const uint32_t high = (crc & 0xFFFF) >> 8;
        const uint32_t index = high ^ load<uint8_t>(data++);
        const uint32_t entry = static_cast<uint32_t>(load<int16_t>(kCrcTable + index * 2));
        crc = ((crc & 0xFFFF) << 8) ^ entry;
    }
    return ~(crc & 0xFFFF) & 0xFFFF;
}

// Clears the interrupt controller's mode and priority registers, then writes
// the {address, value} pairs of a table until a zero address.
void interrupt_registers_init() {
    store<uint16_t>(kIcr, 0);
    store<uint16_t>(kIpra, 0);
    store<uint16_t>(kIprb, 0);
    store<uint16_t>(kIprc, 0);
    for (uint32_t pair = kRegisterPairs; load<uint32_t>(pair) != 0; pair += 8) {
        const uint32_t value = load<uint32_t>(pair + 4);
        store<uint32_t>(load<uint32_t>(pair), value);
    }
}

// Fills the handler tables with {handler, 0} pairs.
void vector_table_init() {
    store<uint32_t>(kTableEnd, 0);
    for (const HandlerEntry& entry : kHandlerEntries) {
        store<uint32_t>(entry.address, entry.handler);
        store<uint32_t>(entry.address + 4, 0);
    }
}

void empty_function() {}

// Copies `bytes` / 4 words. Like the original it runs the loop once before
// testing the count, so a count under 4 would wrap; callers pass whole words.
void copy_words(uint32_t destination, uint32_t source, uint32_t bytes) {
    uint32_t words = bytes >> 2;
    do {
        const uint32_t word = load<uint32_t>(source);
        source += 4;
        store<uint32_t>(destination, word);
        destination += 4;
    } while (--words != 0);
}

uint32_t read_u16_at_offset(uint32_t base, uint32_t offset) { return load<uint16_t>(base + offset); }

void write_u16_at_offset(uint32_t base, uint32_t offset, uint32_t value) {
    store<uint16_t>(base + offset, static_cast<uint16_t>(value));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C035CF8, str_length, game::engine::string_length)
VS2_GAME_FUNCTION(0x0C03ED0E, engine_read_port_d_masked, game::engine::read_port_d_masked)
VS2_GAME_FUNCTION(0x0C03ED20, io_clear_write_hook, game::engine::clear_write_hook)
VS2_GAME_FUNCTION(0x0C03F404, util_compare_bytes_thunk, game::engine::bytes_equal)
VS2_GAME_FUNCTION(0x0C03F440, util_copy_bytes_thunk, game::engine::copy_bytes)
VS2_GAME_FUNCTION(0x0C03F454, util_fill_ff_bytes, game::engine::fill_ff_bytes)
VS2_GAME_FUNCTION(0x0C03F468, util_count_leading_zero_bits, game::engine::count_leading_zero_bits)
VS2_GAME_FUNCTION(0x0C041150, util_noop, game::engine::empty_function)
VS2_GAME_FUNCTION(0x0C043B08, util_crc16_table, game::engine::crc16)
VS2_GAME_FUNCTION(0x0C0499F0, sys_interrupt_regs_init, game::engine::interrupt_registers_init)
VS2_GAME_FUNCTION(0x0C049B20, engine_vector_table_init, game::engine::vector_table_init)
VS2_GAME_FUNCTION(0x0C04C0FA, util_noop_hook, game::engine::empty_function)
VS2_GAME_FUNCTION(0x0C052038, sys_noop_hook, game::engine::empty_function)
VS2_GAME_FUNCTION(0x0C052618, util_copy_words_aligned, game::engine::copy_words)
VS2_GAME_FUNCTION(0x0C052632, util_read_u16_offset, game::engine::read_u16_at_offset)
VS2_GAME_FUNCTION(0x0C052642, util_write_u16_offset, game::engine::write_u16_at_offset)
