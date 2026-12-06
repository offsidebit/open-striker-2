// A scan of the four controller ports for a device whose status bit 2 was just cleared.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kGetPortEntry = 0x0C0310EE;        // maple_get_port_entry(port)
constexpr uint32_t kTouchRequestEntry = 0x0C031102;   // maple_touch_request_entry(port) -> the request entry
constexpr uint32_t kPortNumbers = 0x0C12A584;         // byte per scanned port: its Maple port number
constexpr uint32_t kCurrentBits = 0x0C1B1F98;         // byte per scanned port: bit 2 as last seen
constexpr uint32_t kPreviousBits = 0x0C1B1F94;        // byte per scanned port: the value before that
constexpr uint32_t kActivePorts = 4016;               // context byte: bit per scanned port
constexpr uint32_t kPorts = 4;
constexpr uint32_t kRequestFlagReady = 128;           // request entry word: data received
constexpr uint32_t kEntryStatusByte = 2, kEntryCommandByte = 4, kEntryData = 8;
constexpr uint8_t kEntryCommandData = 8;
constexpr uint32_t kDataStatusByte = 8, kStatusBit = 4;
constexpr uint32_t kPortLoop = 0x0C030E4E;

}  // namespace

// maple_port_touch_scan @0C030E22: for each of the four ports active in the context's byte +4016, looks its entries
// up and moves the port's current bit to its previous byte; when the request entry has data (bit 7) and the port
// entry is idle (status byte 0) with command byte 8, the new bit is bit 2 of byte +8 of the received data. Returns
// the first port (1-based) whose bit went from set to clear, 0 when none did.
uint32_t maple_port_release_scan() {
    GuestFrame frame(40);   // r8..r14, pr, the active-port byte and the port number's address
    store<uint8_t>(frame[0], load<uint8_t>(MapleContext::current().address() + kActivePorts));
    for (uint32_t port = 0; port < kPorts; ++port) {
        loop_back_edge(kPortLoop);   // the original takes it before every port, the first included
        if ((load<uint8_t>(frame[0]) & (1u << port)) == 0) continue;
        store<uint32_t>(frame[4], kPortNumbers + port);
        const uint32_t entry = call_game<uint32_t>(kGetPortEntry, load<uint8_t>(kPortNumbers + port));
        const uint32_t request =
            call_game<uint32_t>(kTouchRequestEntry, load<uint8_t>(load<uint32_t>(frame[4])));
        store<uint8_t>(kPreviousBits + port, load<uint8_t>(kCurrentBits + port));
        if ((load<uint32_t>(request) & kRequestFlagReady) == 0) continue;
        if (load<int8_t>(entry + kEntryStatusByte) != 0) continue;
        if (load<uint8_t>(entry + kEntryCommandByte) != kEntryCommandData) continue;
        const uint8_t bit = load<uint8_t>(load<uint32_t>(entry + kEntryData) + kDataStatusByte) & kStatusBit;
        store<uint8_t>(kCurrentBits + port, bit);
        const uint8_t changed = load<uint8_t>(kPreviousBits + port) ^ bit;
        if (bit == 0 && changed != 0) return port + 1;
    }
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C030E22, maple_port_touch_scan, game::input::maple_port_release_scan)
