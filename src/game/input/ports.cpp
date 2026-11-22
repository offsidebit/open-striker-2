// Controller port bookkeeping on top of the Maple driver: port entry lookups,
// readiness checks, command senders and the frame DMA kick-off.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kBusyByteHolder = 0x0C052610;       // word: address of the byte used as a busy lock
constexpr uint32_t kPortIndexTable = 0x0C12A8D0;       // one word per slot: the Maple port number
constexpr uint32_t kPortInfoTable = 0x0C362338;        // 40-byte records, one per slot
constexpr uint32_t kPortInfoStride = 40;
constexpr uint32_t kBusyMessage = 0x0C12A818;          // string handed to the fatal-error reporter

constexpr uint32_t kGetPortEntry = 0x0C0310EE;         // maple_get_port_entry
constexpr uint32_t kGetRequestEntry = 0x0C03D87A;      // maple_get_request_entry
constexpr uint32_t kReportError = 0x0C03D820;          // takes a message pointer on the stack
constexpr uint32_t kSendCommand = 0x0C03DCF8;          // maple_send_command(port, code, argument pointer, count, ...)
constexpr uint32_t kDeviceGetData = 0x0C0313DA;        // kdDevGetFD(port, 4): pointer to the device info bytes
constexpr uint32_t kTryClaimPort = 0x0C03D8F4;         // returns nonzero when the port cannot be used


// Frame DMA kick-off.
constexpr uint32_t kFrameCount = 0x0C1B1F2C;           // number of frames queued
constexpr uint32_t kFrameCountCopy = 0x0C1B1F34;
constexpr uint32_t kFrameStarted = 0x0C1B1F4C;
constexpr uint32_t kFrameBuffer = 0x0C1B1F54;
constexpr uint32_t kBufferPhysicalMask = 0x1FFFFFE0;
constexpr uint32_t kBufferHeader = 32;                 // the command words start 32 bytes into the aligned buffer
constexpr uint32_t kUncachedBase = 0xA0000000;
constexpr uint32_t kDmaControlWord = 0x80000200;       // low half: constant; high half: frames - 1
constexpr uint32_t kStartDma = 0x0C03DF70;
constexpr uint32_t kStartDmaMode = 9;

constexpr int kErrorStopped = -3;
constexpr int kErrorDmaActive = -1;
constexpr int kErrorLockBusy = -2;

// Test-and-set on the lock byte: sets bit 7 and reports whether it was clear.
bool take_lock() {
    const uint32_t lock = load<uint32_t>(kBusyByteHolder);
    const uint8_t previous = load<uint8_t>(lock);
    store<uint8_t>(lock, previous | 0x80);
    return previous == 0;
}

}  // namespace

// Calls maple_get_request_entry and returns its result.
uint32_t touch_request_entry(uint32_t index) {
    GuestFrame frame(4);  // pr
    return call_game<uint32_t>(kGetRequestEntry, index);
}

// True when the port slot's entry is valid (first byte nonzero) and the
// request entry's first word has bit 1 set.
int port_is_ready(uint32_t slot) {
    const uint32_t port = load<uint32_t>(kPortIndexTable + 4 * slot);
    GuestFrame frame(12);  // saved r14, pr and a local word: the port entry
    const uint32_t entry = call_game<uint32_t>(kGetPortEntry, port);
    store<uint32_t>(frame[0], entry);
    const uint32_t request = call_game<uint32_t>(kGetRequestEntry, port);
    if (load<int8_t>(entry) == 0) return 0;
    return (load<uint32_t>(request) & 2) != 0 ? 1 : 0;
}

// Like port_is_ready, but additionally requires that claiming the port
// (0x0C03D8F4) reports 0.
int port_can_start(uint32_t slot) {
    const uint32_t port = load<uint32_t>(kPortIndexTable + 4 * slot);
    GuestFrame frame(16);  // saved r14, pr and two local words: the request entry (+0), the port entry (+4)
    const uint32_t entry = call_game<uint32_t>(kGetPortEntry, port);
    store<uint32_t>(frame[4], entry);
    const uint32_t request = call_game<uint32_t>(kGetRequestEntry, port);
    store<uint32_t>(frame[0], request);
    if (load<int8_t>(entry) == 0) return 0;
    if (call_game<uint32_t>(kTryClaimPort, port) != 0) return 0;
    return (load<uint32_t>(request) & 2) != 0 ? 1 : 0;
}

// Address of the 40-byte info record of slot `slot`.
uint32_t port_info_record(uint32_t slot) { return slot * kPortInfoStride + kPortInfoTable; }

// Reads the device info bytes of `port` and unpacks them into the output
// record: halfwords at +0 (byte0 + 1), +2 ((byte1 + 1) * 32), +4 (high nibble
// of byte2), bytes at +6 (bits 6-7 of byte3) and +7 (bit 5 of byte3).
// Returns 0, or -1 when the device returns no data.
int port_read_info(uint32_t output_address, uint32_t port) {
    GuestFrame frame(12);  // saved r14, pr and a local word: the port
    store<uint32_t>(frame[0], port);
    const uint32_t data_address = call_game<uint32_t>(kDeviceGetData, port, 4u);
    if (data_address == 0) return -1;
    const DeviceInfoRecord output(output_address);
    const DeviceInfoBytes data(data_address);
    output.set_first(static_cast<uint16_t>(data.byte(0) + 1));
    output.set_second(static_cast<uint16_t>((data.byte(1) + 1) << 5));
    output.set_third((data.byte(2) >> 4) & 0xF);
    output.set_fourth((data.byte(3) >> 6) & 0x3);
    output.set_fifth((data.byte(3) >> 5) & 0x1);
    return 0;
}

// Returns -3 when the driver is stopped, -1 when DMA is already active, -2
// (after reporting a fatal message) when the lock byte was already taken, else 0.
// The lock stays taken on success.
int check_ready() {
    const MapleContext context = MapleContext::current();
    if (context.stop_flag() != 0) return kErrorStopped;
    if ((MapleDmaState(context.dma_state()).enable() & 1) != 0) {
        return kErrorDmaActive;
    }
    if (!take_lock()) {
        GuestFrame frame(8);  // pr and the pushed message
        store<uint32_t>(frame[0], kBusyMessage);
        call_game<void>(kReportError, context.address());
        return kErrorLockBusy;
    }
    return 0;
}

// Sends Maple command 1 with no arguments; returns the sender's result.
uint32_t send_command_1(uint32_t port) {
    GuestFrame frame(12);  // pr and the two pushed zero words
    store<uint32_t>(frame[0], 0);
    store<uint32_t>(frame[4], 0);
    return call_game<uint32_t>(kSendCommand, port, 1u, 0u, 0u);
}

// Sends Maple command 9 with a single argument word (passed by pointer).
uint32_t send_command_9(uint32_t port, uint32_t argument) {
    GuestFrame frame(16);  // pr, the argument word and the two pushed zero words
    store<uint32_t>(frame[0], 0);
    store<uint32_t>(frame[4], 0);
    store<uint32_t>(frame[8], argument);
    return call_game<uint32_t>(kSendCommand, port, 9u, frame[8], 1u);
}

// Builds the command list header for the queued frames in the uncached view
// of the DMA buffer, marks the DMA as started and hands the frame to the
// DMA starter. Does nothing when no frames are queued.
void dma_start_frame() {
    const uint32_t count = load<uint32_t>(kFrameCount);
    if (count == 0) return;
    const uint32_t last = count - 1;
    const uint32_t buffer = (kFrameBuffer & kBufferPhysicalMask) + kBufferHeader;
    store<uint32_t>(kUncachedBase | buffer, (last << 16) | kDmaControlWord);
    store<uint32_t>(kFrameStarted, 1);
    const MapleContext context = MapleContext::current();
    MapleDmaState(context.dma_state()).set_command_buffer(buffer);
    MapleDmaState(context.dma_state()).set_enable(1);
    GuestFrame frame(24);  // saved r13, r14 and pr, the word at +8 whose address is passed, two pushed zero words
    store<uint32_t>(frame[0], 0);
    store<uint32_t>(frame[4], 0);
    store<uint32_t>(frame[8], 1);
    call_game<void>(kStartDma, last * 6, kStartDmaMode, frame[8], 1u);
    store<uint32_t>(kFrameCountCopy, load<uint32_t>(kFrameCount));
}

// Routes pad operation codes 0-9 to their handlers (all take the code in the
// first argument); -1 for anything else.
uint32_t pad_operation(uint32_t operation, uint32_t b, uint32_t c, uint32_t d) {
    static constexpr uint32_t kHandlers[] = {
        0x0C03D9C0, 0x0C03D952, 0x0C03D920, 0x0C03D966, 0x0C03D9A6,
        0x0C03D93E, 0x0C03D992, 0x0C03D9DE, 0x0C03DA14, 0x0C03DA28,
    };
    if (operation >= sizeof kHandlers / sizeof kHandlers[0]) return static_cast<uint32_t>(-1);
    return tail_call_game<uint32_t>(kHandlers[operation], operation, b, c, d);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C031102, maple_touch_request_entry, game::input::touch_request_entry)
VS2_GAME_FUNCTION(0x0C03F238, io_port_is_ready, game::input::port_is_ready)
VS2_GAME_FUNCTION(0x0C03F278, io_port_can_start, game::input::port_can_start)
VS2_GAME_FUNCTION(0x0C1233B4, pad_port_get, game::input::port_info_record)
VS2_GAME_FUNCTION(0x0C031522, pad_read_port_info_b, game::input::port_read_info)
VS2_GAME_FUNCTION(0x0C03D682, maple_check_ready, game::input::check_ready)
VS2_GAME_FUNCTION(0x0C03E8B8, maple_cmd_send_cmd1, game::input::send_command_1)
VS2_GAME_FUNCTION(0x0C03E856, maple_cmd_send_cmd9, game::input::send_command_9)
VS2_GAME_FUNCTION(0x0C03096A, maple_dma_start_frame, game::input::dma_start_frame)
VS2_GAME_FUNCTION(0x0C0316F2, pad_op_dispatch, game::input::pad_operation)
