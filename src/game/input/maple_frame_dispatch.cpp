// Katana Maple driver: per-frame handling of the received frames, port by port and unit by unit.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kDriverContextPointer = 0x0C1C01C4;  // word: address of the driver context
constexpr uint32_t kUnitPresent = 3984;    // context: one byte per unit (6 per port), nonzero = connected
constexpr uint32_t kPortFirstUnit = 0x0C12A888;  // words: index of each port's first unit (0, 6, 12, 18)
constexpr int32_t kPortCount = 4;
constexpr int32_t kUnitsPerPort = 6;       // the device itself and its five expansion sockets

bool unit_present(int32_t unit) {
    return load<int8_t>(load<uint32_t>(kDriverContextPointer) + kUnitPresent + unit) != 0;
}

}  // namespace

// For each port whose main device is connected, takes the received frame and lets every
// connected unit of the port process its reply. Always returns 0.
int32_t mpdrv_frame_recv_main() {
    GuestFrame frame(32);  // seven saved registers and pr
    for (int32_t port = 0; port < kPortCount; ++port) {
        if (!unit_present(load<int32_t>(kPortFirstUnit + 4 * port))) continue;
        call::maple_recv_status_byte_edges(port);
        for (int32_t socket = 0; socket < kUnitsPerPort; ++socket) {
            const int32_t unit = kUnitsPerPort * port + socket;
            if (unit_present(unit)) call::maple_receive_unit(unit, port);
        }
    }
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D6DA, mpdrv_frame_recv_main, game::input::mpdrv_frame_recv_main)
