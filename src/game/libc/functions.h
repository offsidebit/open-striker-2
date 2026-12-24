// Functions of src/game/libc that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// memory.cpp
namespace vs2::game::libc {
uint32_t memset(uint32_t dst, uint8_t value, uint32_t count);
}  // namespace vs2::game::libc
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03CE68, game::libc::memset> mem_set_bytes{};
}  // namespace vs2::game::call

