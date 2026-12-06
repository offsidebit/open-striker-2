// The fourth flash ROM BIOS call (selector 3), a sibling of bios_call_index0/1 and bios_flash_write
// (engine/system_calls.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kFlashVector = 0x8C0000B8;   // word: the flash ROM BIOS entry; r7 selects the call
constexpr uint32_t kSelector = 3;

}  // namespace

// engine_vector_b8_mode3 @0C03F38C: jumps to the flash ROM BIOS entry with r7 = 3 and the first three argument
// registers as given; returns what the BIOS returns.
uint32_t flash_call_3(uint32_t a, uint32_t b, uint32_t c) {
    return tail_call_game<uint32_t>(load<uint32_t>(kFlashVector), a, b, c, kSelector);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F38C, engine_vector_b8_mode3, game::engine::flash_call_3)
