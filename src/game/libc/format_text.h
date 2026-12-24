// Text formatting for the debug texts (gfx/debug_text.cpp) and the controller driver's messages.
#pragma once
#include <cstdint>
#include <string>

#include "abi.h"

namespace vs2::game::libc {

// `message.format` with its values, as printf writes it.
std::string format_text(const PrintfWords& message);

// Writes `text` and its terminating zero to game memory.
void store_text(uint32_t address, const std::string& text);

}  // namespace vs2::game::libc
