// The sprite variant of a side slot's cell (hud_draw_side_slot and hud_cell_blink_draw draw three of them).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// hud_cell_blink_phase: maps the low byte of `state`: 0 gives 1, 1 gives 0, anything else 2. T is the original's
// last cmp/eq (clear only for values above 2).
uint32_t cell_blink_phase(uint32_t state) {
    const uint32_t value = state & 0xFF;
    g_cpu.t = value <= 2;
    if (value == 0) return 1;
    if (value == 1) return 0;
    return 2;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09BFB2, hud_cell_blink_phase, game::hud::cell_blink_phase)
