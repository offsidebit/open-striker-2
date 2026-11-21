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

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C0308BC, maple_vblank_handler, game::input::maple_vblank_handler)
