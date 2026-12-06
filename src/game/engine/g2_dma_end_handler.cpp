// The G2 DMA channels' end-of-transfer interrupt handler, which engine_init_hw_tables (g2_dma_tables_init.cpp)
// registers for each of the four channels with the channel's 52-byte entry as its argument.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// math_tail_helper_37: for the channel of `entry` (its index at +0): writes 0 to the channel's enable register
// (register base + 32 * channel + 20), clears the entry's words +44 and sets +48 to 1, counts the transfer in the
// channel's word at +236 of the state block, and acknowledges the interrupt by writing bit 15 + channel to the
// status register whose address is at 0C18AB5C. Then, when the entry has a completion callback (+28), continues
// into it (a tail call) with its argument (+32), the acknowledged bit and 0, and returns its result; otherwise
// returns the state block's address (what the original leaves in r0).
uint32_t g2_dma_end_handler(uint32_t entry) {
    constexpr uint32_t kStatePointer = 0x0C18AB64;     // word: the G2 DMA state block (its +0: the register base)
    constexpr uint32_t kStatusPointer = 0x0C18AB5C;    // word: the interrupt status register to acknowledge
    constexpr uint32_t kChannelRegisterBytes = 32, kEnableRegister = 20;
    constexpr uint32_t kTransferCounts = 236;          // a word per channel in the state block
    constexpr uint32_t kEntryWord44 = 44, kEntryWord48 = 48;
    constexpr uint32_t kCallback = 28, kCallbackArgument = 32;
    constexpr uint32_t kFirstEndBit = 15;
    const uint32_t channel = load<uint32_t>(entry);
    const uint32_t registers = load<uint32_t>(load<uint32_t>(kStatePointer));
    store<uint32_t>(registers + channel * kChannelRegisterBytes + kEnableRegister, 0);
    store<uint32_t>(entry + kEntryWord44, 0);
    store<uint32_t>(entry + kEntryWord48, 1);
    const uint32_t countIndex = load<uint32_t>(entry);
    const uint32_t state = load<uint32_t>(kStatePointer);
    const uint32_t count = countIndex * 4 + kTransferCounts + state;
    store<uint32_t>(count, load<uint32_t>(count) + 1);
    const uint32_t bitIndex = load<uint32_t>(entry);
    const uint32_t status = load<uint32_t>(kStatusPointer);
    const uint32_t endBit = op_shad(1, bitIndex + kFirstEndBit);
    store<uint32_t>(status, endBit);
    if (load<uint32_t>(entry + kCallback) == 0) return state;
    const uint32_t argument = load<uint32_t>(entry + kCallbackArgument);
    return tail_call_game<uint32_t>(load<uint32_t>(entry + kCallback), argument, endBit, 0u);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0435A4, math_tail_helper_37, game::engine::g2_dma_end_handler)
