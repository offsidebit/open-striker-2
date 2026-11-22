// The Maple driver's vertical-blank interrupt handler (registered for interrupt source 2304 by
// maple_init_state).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

// Driver counters (a 56-byte block cleared at initialisation).
class MapleCounters : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t vblanks() const { return load<uint32_t>(at(8)); }          // every vertical blank
    void set_vblanks(uint32_t n) const { store<uint32_t>(at(8), n); }
    uint32_t external_vblanks() const { return load<uint32_t>(at(20)); }  // those handled by the callback alone
    void set_external_vblanks(uint32_t n) const { store<uint32_t>(at(20), n); }
};
constexpr uint32_t kCounters = 0x0C1B1C98;
constexpr uint32_t kExternalMode = 0x0C1B1F20;    // word: nonzero = the driver's own vblank work is suspended
constexpr uint32_t kFrameCallback = 0x0C1B1CD0;   // word: callback(0, -1, vblank count, 0), or 0
constexpr uint32_t kVblankService = 0x0C030C44;   // the driver's per-vblank work (still generated)
constexpr int32_t kCallbackSecondArgument = -1;  // fixed by the driver; meaning unknown

}  // namespace

// Counts the vertical blank, then either runs the driver's vblank work or, while that is
// suspended, only calls the registered frame callback. Returns nothing of its own: r0 keeps
// the last callee's result, as in the original.
void maple_vblank_handler() {
    const MapleCounters counters(kCounters);
    counters.set_vblanks(counters.vblanks() + 1);
    if (load<uint32_t>(kExternalMode) == 0) {
        tail_call_game(kVblankService);
        return;
    }
    counters.set_external_vblanks(counters.external_vblanks() + 1);
    const uint32_t callback = load<uint32_t>(kFrameCallback);
    if (callback == 0) return;
    GuestFrame frame(12);  // two saved registers and pr
    call_game(callback, 0, kCallbackSecondArgument, counters.vblanks(), 0);
}

// Per-vblank work of the Maple driver, run from the interrupt with interrupts masked (it raises SR.IMASK to 15 and
// leaves it there; the exception return restores SR). While the last frame's DMA is still flagged in flight
// (0C1B1F4C) it only clears the flag and counts a skipped vblank (0C1B1F50). Otherwise it counts a serviced vblank
// (counters +12), polls the driver, starts the next frame's DMA and calls every non-null entry of the 32-word
// callback table at 0C1B19D8 (each word is read twice, as in the original).
void sys_run_vblank_callbacks() {
    constexpr uint32_t kFrameInFlight = 0x0C1B1F4C, kFramesSkipped = 0x0C1B1F50;
    constexpr uint32_t kServicedVblanks = kCounters + 12;
    constexpr uint32_t kServicePoll = 0x0C030EEC;       // maple_service_poll
    constexpr uint32_t kStartFrameDma = 0x0C03096A;     // maple_dma_start_frame
    constexpr uint32_t kCallbackTable = 0x0C1B19D8;
    constexpr uint32_t kCallbackCount = 32;
    constexpr uint32_t kImaskBits = 0xF0;
    GuestFrame frame(24);   // r10..r14 and pr
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | kImaskBits);
    if (load<uint32_t>(kFrameInFlight) != 0) {
        store<uint32_t>(kFrameInFlight, 0);
        store<uint32_t>(kFramesSkipped, load<uint32_t>(kFramesSkipped) + 1);
        return;
    }
    store<uint32_t>(kServicedVblanks, load<uint32_t>(kServicedVblanks) + 1);
    call_game(kServicePoll);
    call_game(kStartFrameDma);
    for (uint32_t i = 0; i < kCallbackCount; ++i) {
        const uint32_t entry = kCallbackTable + 4 * i;
        if (load<uint32_t>(entry) != 0) call_game(load<uint32_t>(entry));
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C0308BC, maple_vblank_handler, game::input::maple_vblank_handler)
VS2_GAME_FUNCTION(0x0C0308FE, sys_run_vblank_callbacks, game::input::sys_run_vblank_callbacks)
