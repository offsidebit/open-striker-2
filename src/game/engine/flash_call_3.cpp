// The fourth flash ROM BIOS call (selector 3, erase), a sibling of bios_call_index0/1 and bios_flash_write
// (engine/system_calls.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kFlashVector = 0x8C0000B8;   // word: the flash ROM BIOS entry; r7 selects the call
constexpr uint32_t kSelector = 3;

}  // namespace

// engine_vector_b8_mode3 @0C03F38C: erases the flash partition that starts at `offset`. Returns what the BIOS
// returns, 0 or -1.
int32_t flash_erase(uint32_t offset) {
    return tail_call_game<int32_t>(load<uint32_t>(kFlashVector), offset, 0u, 0u, kSelector);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F38C, engine_vector_b8_mode3, game::engine::flash_erase)
