// The controller class of a side: the capability class word (+0) of the port summary records that
// maple_refresh_port_summaries rebuilds (2047, 0x0F06FE, or -2 when the controller is not a supported pad).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"

namespace vs2::game::match {
namespace {

constexpr int32_t kUnsupported = -2;

}  // namespace

// side_controller_class (0C085CD8): `side` 0 or 1 reads port 0 or 1; side 2 (both ports) reads port 0 and,
// when that one is unsupported, port 1. For the unsupported class it tail-calls 0C114058, which draws a bordered HUD
// panel (presumably a notice about the controller). Any other side value does nothing.
void side_controller_class(int32_t side) {
    uint32_t first, second;
    {
        // Saved r13, pr and the spilled side.
        GuestFrame frame(12);
        first = call::pad_port_get(0);
        second = call::pad_port_get(1);
    }
    switch (side) {
        case 0:
            if (load<int32_t>(first) != kUnsupported) return;
            break;
        case 1:
            if (load<int32_t>(second) != kUnsupported) return;
            break;
        case 2:
            if (load<int32_t>(first) != kUnsupported || load<int32_t>(second) != kUnsupported) return;
            break;
        default: return;
    }
    call::hud_draw_bordered_unit_panel.tail();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C085CD8, side_controller_class, game::match::side_controller_class)
