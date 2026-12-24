// Waiting for a TA/texture DMA to complete: an idle loop (src/cpu/original.cpp), where emulated time passes.
#include "abi.h"
#include "gfx/functions.h"

namespace vs2::game::gfx {
// ta_dma_wait_key_idle: waits until the TA/texture DMA of `key` has completed. Returns 1.
// The original keeps pr and the key on its stack and reloads the key for every poll.
uint32_t ta_dma_wait_key_idle(uint32_t key) {
    for (;;) {
        if (static_cast<uint32_t>(call::ta_dma_key_idle(key)) == 1) break;
        wait_for_hardware();
    }
    return 1;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C054A80, ta_dma_wait_key_idle, game::gfx::ta_dma_wait_key_idle)
