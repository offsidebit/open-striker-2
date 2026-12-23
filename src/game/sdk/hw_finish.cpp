// Katana SDK (libshinobi) syHwFinish: the hardware shutdown, run with every interrupt masked.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::sdk {

// syHwFinish: masks interrupts (level 15), calls the shutdown hook (an empty function in this game) and the cache
// shutdown (sdk_or_flags_jump, engine/cache_shutdown.cpp), then puts the interrupt mask back. The saved level is kept
// in the frame; returns the status register as restored (what the original leaves in r0).
uint32_t sy_hw_finish() {
    constexpr uint32_t kAllMasked = 15;
    GuestFrame frame(8);   // pr, then the saved interrupt level
    store<uint32_t>(frame[0], interrupt_mask());
    set_interrupt_mask(kAllMasked);
    call::engine_hw_finish_hook_empty();
    call::sdk_or_flags_jump();
    return set_interrupt_mask(load<uint32_t>(frame[0]));
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04998A, syHwFinish, game::sdk::sy_hw_finish)
