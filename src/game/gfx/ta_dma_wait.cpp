// Waiting for a TA/texture DMA to complete: an idle loop (tools/recomp/idle_loops.txt), where emulated time passes.
#include "abi.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kTaDmaKeyIdle = 0x0C0549F8;   // ta_dma_key_idle(key): 1 once that key's DMA has completed
constexpr uint32_t kWaitLoopHead = 0x0C054A86;

}  // namespace

// ta_dma_wait_key_idle: waits (an idle loop: time passes at its back-edge) until the TA/texture DMA of `key` has
// completed. Returns 1. The original keeps pr and the key on its stack and reloads the key for every poll.
uint32_t ta_dma_wait_key_idle(uint32_t key) {
    GuestFrame frame(8);
    store<uint32_t>(frame[4], g_cpu.pr);
    store<uint32_t>(frame[0], key);
    for (;;) {
        if (call_game<uint32_t>(kTaDmaKeyIdle, load<uint32_t>(frame[0])) == 1) break;
        idle_back_edge(kWaitLoopHead);
    }
    return 1;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C054A80, ta_dma_wait_key_idle, game::gfx::ta_dma_wait_key_idle)
