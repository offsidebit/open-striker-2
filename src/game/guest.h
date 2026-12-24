// Typed access to game memory.
//
// Game data lives in the emulated 16 MB main RAM and is addressed with 32-bit
// SH-4 addresses. Rewritten game code reads and writes it through these
// helpers - never through host pointers - so that every access goes through
// the same memory map as the recompiled code (hardware registers included).
//
// A record in game memory is described by a small view class holding its
// address, with one accessor per known field:
//
//     class Player : public GuestRecord {
//     public:
//         using GuestRecord::GuestRecord;
//         float stamina() const { return load<float>(at(0x48)); }
//     };
#pragma once
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "rc_runtime.h"

namespace vs2::game {

// The game's data lives in main memory, and load and store read and write it there, whatever the upper address bits say
// (cached and uncached addresses are the same memory). Anything else - the console's registers, video and sound
// memory, the store queues - is on the bus: see bus::load and bus::store.
#ifndef VS2_ADDRESS_CHECK
template <typename T>
inline T load(uint32_t address) {
    static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 4, "game memory holds 8/16/32-bit values");
    T value;
    std::memcpy(&value, g_ram + (address & 0xFFFFFF), sizeof value);
    return value;
}

template <typename T>
inline void store(uint32_t address, T value) {
    static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 4, "game memory holds 8/16/32-bit values");
    std::memcpy(g_ram + (address & 0xFFFFFF), &value, sizeof value);
}
#else
// A build with -DVS2_ADDRESS_CHECK=ON lists every load and store of an address outside main memory (once a line).
void note_address(const char* file, int line, uint32_t address);
template <typename T>
inline T load(uint32_t address, const char* file = __builtin_FILE(), int line = __builtin_LINE()) {
    if (!is_ram(address)) note_address(file, line, address);
    T value;
    std::memcpy(&value, g_ram + (address & 0xFFFFFF), sizeof value);
    return value;
}
template <typename T>
inline void store(uint32_t address, T value, const char* file = __builtin_FILE(), int line = __builtin_LINE()) {
    if (!is_ram(address)) note_address(file, line, address);
    std::memcpy(g_ram + (address & 0xFFFFFF), &value, sizeof value);
}
#endif

// Any address: main memory or a device.
namespace bus {
template <typename T>
T load(uint32_t address) {
    static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 4, "game memory holds 8/16/32-bit values");
    if constexpr (sizeof(T) == 1) {
        return static_cast<T>(R8(address));
    } else if constexpr (sizeof(T) == 2) {
        return static_cast<T>(R16(address));
    } else {
        const uint32_t bits = R32(address);
        T value;
        std::memcpy(&value, &bits, sizeof value);
        return value;
    }
}

template <typename T>
void store(uint32_t address, T value) {
    static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 4, "game memory holds 8/16/32-bit values");
    if constexpr (sizeof(T) == 1) {
        W8(address, static_cast<uint8_t>(value));
    } else if constexpr (sizeof(T) == 2) {
        W16(address, static_cast<uint16_t>(value));
    } else {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof bits);
        W32(address, bits);
    }
}
}  // namespace bus

// The bit pattern of a float, as the game stores it in a 32-bit word.
inline uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// A signed byte used as a table index, sign-extended to a 32-bit word the way the original (`mov.b`) does before
// scaling it: index -1 addresses the word before the table.
inline uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

// Base of a view of a record in game memory.
class GuestRecord {
public:
    explicit GuestRecord(uint32_t address) : address_(address) {}
    uint32_t address() const { return address_; }
    explicit operator bool() const { return address_ != 0; }

protected:
    uint32_t at(uint32_t offset) const { return address_ + offset; }

private:
    uint32_t address_;
};

}  // namespace vs2::game
