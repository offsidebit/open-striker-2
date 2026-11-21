// memcpy of the C library linked into the game. It is overlap-safe (it behaves like memmove):
// it copies forwards when the destination lies below the source and backwards otherwise.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Copies `count` units of type T, lowest address first.
template <typename T>
void copy_forward(uint32_t destination, uint32_t source, uint32_t count) {
    for (; count != 0; --count, destination += sizeof(T), source += sizeof(T)) {
        store<T>(destination, load<T>(source));
    }
}

// Copies `count` units of type T ending at destination_end / source_end, highest address first.
template <typename T>
void copy_backward(uint32_t destination_end, uint32_t source_end, uint32_t count) {
    for (; count != 0; --count) {
        source_end -= sizeof(T);
        destination_end -= sizeof(T);
        store<T>(destination_end, load<T>(source_end));
    }
}

}  // namespace

// The unit is the widest of byte, halfword and word that divides both addresses and the size.
uint32_t memcpy(uint32_t destination, uint32_t source, uint32_t size) {
    if (destination == source || size == 0) return destination;
    const uint32_t alignment = destination | source | size;
    if (destination < source) {
        if (alignment & 1) {
            copy_forward<uint8_t>(destination, source, size);
        } else if (alignment & 3) {
            copy_forward<uint16_t>(destination, source, size >> 1);
        } else {
            copy_forward<uint32_t>(destination, source, size >> 2);
        }
    } else {
        if (alignment & 1) {
            copy_backward<uint8_t>(destination + size, source + size, size);
        } else if (alignment & 3) {
            copy_backward<uint16_t>(destination + size, source + size, size >> 1);
        } else {
            copy_backward<uint32_t>(destination + size, source + size, size >> 2);
        }
    }
    return destination;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03CDA8, memcpy, game::engine::memcpy)
