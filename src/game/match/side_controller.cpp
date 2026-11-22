// The controller class of a side: the capability class word (+0) of the port summary records that
// maple_refresh_port_summaries rebuilds (2047, 0x0F06FE, or -2 when the controller is not a supported pad).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPortSummary = 0x0C1233B4;       // pad_port_get(port) -> the port's summary record
constexpr uint32_t kShowUnsupported = 0x0C114058;   // () draws a bordered HUD panel
constexpr int32_t kUnsupported = -2;

}  // namespace

// side_controller_class (0C085CD8): `side` 0 or 1 reads port 0 or 1; side 2 (both ports) reads port 0 and,
// when that one is unsupported, port 1. Returns the class read; when it is the unsupported class, tail-calls
// 0C114058, which draws a bordered HUD panel (presumably a notice about the controller), and returns its
// result. Any other side value is returned as is.
int32_t side_controller_class(int32_t side) {
    uint32_t first, second;
    {
        // Saved r13, pr and the spilled side.
        GuestFrame frame(12);
        first = call_game<uint32_t>(kPortSummary, 0);
        second = call_game<uint32_t>(kPortSummary, 1);
    }
    int32_t value;
    switch (side) {
        case 0:
            value = load<int32_t>(first);
            if (value != kUnsupported) return value;
            break;
        case 1:
            value = load<int32_t>(second);
            if (value != kUnsupported) return value;
            break;
        case 2:
            value = load<int32_t>(first);
            if (value != kUnsupported) return value;
            value = load<int32_t>(second);
            if (value != kUnsupported) return value;
            break;
        default: return side;
    }
    return tail_call_game<int32_t>(kShowUnsupported);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C085CD8, side_controller_class, game::match::side_controller_class)
