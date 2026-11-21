// The vibration unit of each controller port (0 or 1): the byte at 0C35DECC + port names the maple sub-unit it
// currently drives.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::input {

// Finds the vibration unit of controller `port`: its two candidate sub-units are the byte pair port * 2 in the table
// at 0C17FBD0 (1, 2 for port 0; 7, 8 for port 1). The first one that vibration_unit_present (through the stub
// 0C024120) accepts is recorded in the port's byte and the result is 1; when neither is present nothing is stored
// and the result is 0. Only ports 0 and 1 are ever passed (the table copy holds four bytes).
int32_t find_vibration_unit(uint32_t port_argument) {
    constexpr uint32_t kCandidateTable = 0x0C17FBD0;
    constexpr uint32_t kCandidateBytes = 4, kCandidatesPerPort = 2;
    constexpr uint32_t kUnitByPort = 0x0C35DECC;
    constexpr uint32_t kUnitPresent = 0x0C024120;    // thunk to the unit-availability test (unit) -> nonzero when usable
    constexpr uint32_t kFrameBytes = 36;           // six saved registers, pr and the eight bytes of locals
    constexpr uint32_t kLocalTableAt = 4;
    GuestFrame frame(kFrameBytes);
    copy_bytes(frame[kLocalTableAt], kCandidateTable, kCandidateBytes);
    const uint32_t port = port_argument & 0xFF;
    store<uint32_t>(frame[0], kUnitByPort + port);   // spilled address of the port's byte (on the unit check's stack)
    for (uint32_t i = 0; i < kCandidatesPerPort; ++i) {
        const uint8_t unit = load<uint8_t>(frame[kLocalTableAt + kCandidatesPerPort * port + i]);
        if (call_game<int32_t>(kUnitPresent, static_cast<uint32_t>(unit)) != 0) {
            store<uint8_t>(kUnitByPort + port, load<uint8_t>(frame[kLocalTableAt + kCandidatesPerPort * port + i]));
            return 1;
        }
    }
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C116C8E, vibration_find_unit, game::input::find_vibration_unit)
