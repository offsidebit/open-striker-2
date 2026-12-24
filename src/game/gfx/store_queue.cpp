// Writing to the tile accelerator through the SH-4 store queues.
//
// The store queues are two 32-byte write buffers mapped at 0xE0000000..0xE3FFFFFF (address bit 5 selects the queue).
// The game fills a queue with eight 32-bit stores and then issues `pref` on an address in that area, which sends
// the 32 bytes out in one burst to the external address the queue was set up for (here the TA's polygon FIFO).
// On any other address `pref` is only a cache prefetch hint and has no effect on the emulated state.
//
// Every store into the queue area and every flushing `pref` stays a hardware access, in the original's order: the
// queue words go through `bus::store<uint32_t>` (W32 routes the area to the queue buffers) and the flush through
// mem_pref, exactly as the recompiled code does.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {

// Sends a filled store queue out (`pref` on `queueAddress`). The line-drawing code calls it through a function
// pointer after writing the eight words of a TA vertex to the queue.
void store_queue_flush(uint32_t queueAddress) { mem_pref(queueAddress); }

// Copies `bytes` bytes from `source` to `destination` (usually a store queue; the callers flush it afterwards).
// When all three are multiples of 8 the copy moves 64-bit register pairs (`fschg` around paired fmov: each pair is
// read, then written in address order); otherwise 32-bit words. The counts are decremented-and-tested after each
// step, so a zero count copies 2^32 units, as on the original.
void sq_copy_vertex_block(uint32_t destination, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kPairAlignment = 7;
    vector_unit::require_single_moves("sq_copy_vertex_block entered with FPSCR.SZ=1");
    if (((destination | source | bytes) & kPairAlignment) == 0) {
        uint32_t pairs = bytes >> 3;
        do {
            const uint32_t first = bus::load<uint32_t>(source), second = bus::load<uint32_t>(source + 4);
            source += 8;
            bus::store<uint32_t>(destination, first);
            bus::store<uint32_t>(destination + 4, second);
            destination += 8;
        } while (--pairs != 0);
        return;
    }
    uint32_t words = bytes >> 2;
    do {
        const uint32_t word = bus::load<uint32_t>(source);
        source += 4;
        bus::store<uint32_t>(destination, word);
        destination += 4;
    } while (--words != 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0375AA, store_queue_flush, game::gfx::store_queue_flush)
VS2_GAME_FUNCTION(0x0C058A20, sq_copy_vertex_block, game::gfx::sq_copy_vertex_block)
