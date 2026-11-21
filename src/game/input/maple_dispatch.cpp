// Per-frame dispatch of the Maple port state machine: for every port whose
// record asks for a command, the matching command sender is started.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kRingAdvance = 0x0C03DCB4;
constexpr uint32_t kSendCommand1 = 0x0C03E8B8;
constexpr uint32_t kSendCommand2 = 0x0C03E984;
constexpr uint32_t kSendCommand3 = 0x0C03E940;
constexpr uint32_t kSendCommand4 = 0x0C03E8FC;
constexpr uint32_t kSendCommand9 = 0x0C03E856;
constexpr uint32_t kSetDoneFlag = 0x0C03EC9C;
constexpr uint32_t kSendCommand = 0x0C03DCF8;  // (port, code, argument pointer, count, two stack words)

constexpr uint32_t kPortCount = 24;

// Context offsets.
constexpr uint32_t kPortRecordStride = 44;
constexpr uint32_t kPortArgsStride = 120;

// Requested command codes handled here.
constexpr uint32_t kRequestDeviceInfo = 1;
constexpr uint32_t kRequestCommand2 = 2;
constexpr uint32_t kRequestCommand3 = 3;
constexpr uint32_t kRequestCommand4 = 4;
constexpr uint32_t kRequestGetCondition = 9;

// Sends a command that carries no arguments (two zero stack words follow the
// saved return address).
uint32_t send_plain(uint32_t port, uint32_t code) {
    GuestFrame frame(12);
    store<uint32_t>(frame[0], 0);
    store<uint32_t>(frame[4], 0);
    return call_game<uint32_t>(kSendCommand, port, code, 0u, 0u);
}

}  // namespace

// Maple command 4 sender: no arguments.
uint32_t send_command_4(uint32_t port) { return send_plain(port, 4); }

// Maple command 3 sender: no arguments.
uint32_t send_command_3(uint32_t port) { return send_plain(port, 3); }

// Maple command 2 sender: no arguments.
uint32_t send_command_2(uint32_t port) { return send_plain(port, 2); }

// Starts the command each port has requested, then marks the ring as done.
// Ports whose busy byte is set, or that are not in use, are skipped.
uint32_t dispatch_port_requests() {
    GuestFrame frame(32);
    const MapleContext context = MapleContext::current();
    if (static_cast<int32_t>(context.ring_pending()) > 0) {
        call_game<uint32_t>(kRingAdvance, context.ring_pending());
    }
    uint32_t record = context.port_table();
    uint32_t arguments = context.request_table();   // 120-byte argument blocks, one per port
    for (uint32_t port = 0; port < kPortCount; ++port) {
        const bool in_use = MapleContext::current().port_active_signed(port) != 0;
        if (in_use && MaplePortRecord(record).busy() == 0) {
            switch (MaplePortRecord(record).request()) {
                case kRequestDeviceInfo:
                    call_game<uint32_t>(kSendCommand1, port);
                    break;
                case kRequestCommand2:
                    call_game<uint32_t>(kSendCommand2, port);
                    break;
                case kRequestCommand3:
                    call_game<uint32_t>(kSendCommand3, port);
                    break;
                case kRequestCommand4:
                    call_game<uint32_t>(kSendCommand4, port);
                    break;
                case kRequestGetCondition: {
                    // The argument word is passed as is unless its low bit is set, then it becomes 1.
                    const uint32_t word = load<uint32_t>(arguments);
                    call_game<uint32_t>(kSendCommand9, port, (word & 1) != 0 ? 1u : word);
                    break;
                }
                default:
                    break;
            }
        }
        arguments += kPortArgsStride;
        record += kPortRecordStride;
    }
    call_game<uint32_t>(kSetDoneFlag);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E8FC, maple_cmd_send_cmd4, game::input::send_command_4)
VS2_GAME_FUNCTION(0x0C03E940, maple_cmd_send_cmd3, game::input::send_command_3)
VS2_GAME_FUNCTION(0x0C03E984, maple_cmd_send_cmd2, game::input::send_command_2)
VS2_GAME_FUNCTION(0x0C03D3B0, maple_dispatch_port_requests, game::input::dispatch_port_requests)
