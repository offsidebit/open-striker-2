// Stopping a running gdFs file request (most likely gdFsReqStop; gd_fs_close in gdfs.cpp calls it): the server is
// run until the request is no longer being started, the drive is given a moment, then the device's stop entry is
// called for the request's command and the request is waited for.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

// Request fields.
constexpr uint32_t kFileSystem = 0;          // word: the server context that owns the request
constexpr uint32_t kCommandId = 60;          // word: what the device's read entry returned
constexpr uint32_t kStarting = 64;           // word: 1 once the device has taken the command
constexpr uint32_t kFlag72 = 72;             // u16, set to 3 when the stop is issued
constexpr uint32_t kOpen = 76;               // s16, zero for a closed request
constexpr uint32_t kStatus = 80;             // s16: 2..4 busy

// Server context fields.
constexpr uint32_t kServerCurrentRequest = 28;
constexpr uint32_t kServerHandlers = 12, kHandlerStop = 20;   // the device's handler table and its stop entry
constexpr uint32_t kServerDevice = 60, kDeviceServer = 72;    // the device object and its server poll entry

constexpr uint32_t kReadTimer = 0x0C031D1C;      // tmr_read_counter0() -> TCNT0
constexpr uint32_t kCounterDelta = 0x0C031D32;   // tmr_read_counter0_diff(earlier, later) -> counts elapsed
constexpr uint32_t kWaitComplete = 0x0C02144C;   // gdFsWaitCompleteReq(request)
constexpr uint32_t kTimeoutCounts = 0x00EE6B28;  // the wait for the device to take the command
constexpr uint32_t kSettleCounts = 1563;         // the pause before the stop is issued

constexpr int16_t kBusyStatus = 2, kBusyStatusLast = 4;
constexpr int32_t kErrorClosed = -10, kErrorNotServed = -13, kErrorTimedOut = -21;
constexpr uint16_t kStopIssued = 3;

constexpr uint32_t kStartLoop = 0x0C021B78;      // the original's back-edges
constexpr uint32_t kSettleLoop = 0x0C021BC4;

bool is_busy(uint32_t request) {
    const int16_t status = load<int16_t>(request + kStatus);
    return status == kBusyStatus || status == kBusyStatusLast;
}

void restore_level(uint32_t level) {
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kInterruptMaskBits) | (level & 15) << kInterruptMaskShift);
}

}  // namespace

// gdfs_start_request_with_timer_and_wait @0C021B2E: stops request `request`. Returns -10 for a closed request, 0
// (with the status cleared) when it is not busy, -13 when the server is serving another request and -21 when the
// device has not taken the command (request +64 = 1) within the time-out; otherwise, after a short pause, calls
// the device's stop entry with the request's command (interrupts masked), sets +72 to 3 and returns what
// gdFsWaitCompleteReq returns. The checks are repeated with interrupts masked before the stop.
int32_t gdfs_request_stop(uint32_t request) {
    GuestFrame frame(28);   // r9..r14 and pr
    if (request == 0 || load<int16_t>(request + kOpen) == 0) return kErrorClosed;
    if (!is_busy(request)) {
        store<uint16_t>(request + kStatus, 0);
        return 0;
    }
    if (load<uint32_t>(load<uint32_t>(request + kFileSystem) + kServerCurrentRequest) != request) return kErrorNotServed;

    const uint32_t start = call_game<uint32_t>(kReadTimer);
    while (load<uint32_t>(request + kStarting) != 1) {
        loop_back_edge(kStartLoop);
        if (!is_busy(request)) {
            store<uint16_t>(request + kStatus, 0);
            return 0;
        }
        const uint32_t now = call_game<uint32_t>(kReadTimer);
        const uint32_t elapsed = call_game<uint32_t>(kCounterDelta, start, now);
        if (elapsed > kTimeoutCounts) return kErrorTimedOut;
        // The server poll reads no argument; it gets the registers the original leaves (the elapsed count and the
        // time-out).
        const uint32_t device = load<uint32_t>(load<uint32_t>(request + kFileSystem) + kServerDevice);
        call_game(load<uint32_t>(device + kDeviceServer), elapsed, kTimeoutCounts);
    }

    const uint32_t settleStart = call_game<uint32_t>(kReadTimer);
    for (;;) {
        const uint32_t now = call_game<uint32_t>(kReadTimer);
        if (call_game<uint32_t>(kCounterDelta, settleStart, now) >= kSettleCounts) break;
        loop_back_edge(kSettleLoop);
    }

    const uint32_t level = (get_sr(&g_cpu) >> kInterruptMaskShift) & 15;
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kInterruptMaskBits) | kInterruptMaskBits);
    if (!is_busy(request)) {
        store<uint16_t>(request + kStatus, 0);
        restore_level(level);
        return 0;
    }
    if (load<uint32_t>(load<uint32_t>(request + kFileSystem) + kServerCurrentRequest) != request) {
        restore_level(level);
        return kErrorNotServed;
    }
    const uint32_t handlers = load<uint32_t>(load<uint32_t>(request + kFileSystem) + kServerHandlers);
    call_game(load<uint32_t>(handlers + kHandlerStop), load<uint32_t>(request + kCommandId),
              static_cast<uint32_t>(kErrorNotServed));
    store<uint16_t>(request + kFlag72, kStopIssued);
    restore_level(level);
    return call_game<int32_t>(kWaitComplete, request);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C021B2E, gdfs_start_request_with_timer_and_wait, game::sdk::gdfs_request_stop)
