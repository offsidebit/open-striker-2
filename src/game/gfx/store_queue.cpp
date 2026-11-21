// Writing to the tile accelerator through the SH-4 store queues.
//
// The store queues are two 32-byte write buffers mapped at 0xE0000000..0xE3FFFFFF (address bit 5 selects the queue).
// The game fills a queue with eight 32-bit stores and then issues `pref` on an address in that area, which sends
// the 32 bytes out in one burst to the external address the queue was set up for (here the TA's polygon FIFO).
// On any other address `pref` is only a cache prefetch hint and has no effect on the emulated state.
//
// Every store into the queue area and every flushing `pref` stays a hardware access, in the original's order: the
// queue words go through `store<uint32_t>` (W32 routes the area to the queue buffers) and the flush through
// mem_pref, exactly as the recompiled code does.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Sends a filled store queue out (`pref` on `queueAddress`). The line-drawing code calls it through a function
// pointer after writing the eight words of a TA vertex to the queue.
void store_queue_flush(uint32_t queueAddress) {
    mem_pref(queueAddress);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0375AA, store_queue_flush, game::gfx::store_queue_flush)
