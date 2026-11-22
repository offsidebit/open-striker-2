// The GD-ROM file system of the Katana SDK (libshinobi gdFs*): waiting for a file request to complete.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

// A gdFs file request (84 bytes; one per open file). Only the fields used here are named.
class GdFsRequest : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t file_system() const { return load<uint32_t>(at(0)); }      // the server context that owns it
    uint32_t progress() const { return load<uint32_t>(at(24)); }        // advances while data arrives
    int16_t error() const { return load<int16_t>(at(82)); }             // error code of a failed request
};

// The server context's device object (the fifth argument of file_ctx_init) and its server entry.
constexpr uint32_t kContextDevice = 60;
constexpr uint32_t kDeviceServer = 72;   // gdfs_server_poll for the GD-ROM device

constexpr uint32_t kReadTimer = 0x0C031D1C;     // tmr_read_counter0() -> TCNT0 (counts down)
constexpr uint32_t kCounterDelta = 0x0C031D32;  // (earlier, later) -> earlier - later: counts elapsed
constexpr uint32_t kGetStatus = 0x0C021B00;     // file_get_status(request) -> status

// Request states (file_get_status).
constexpr int32_t kStatusIdle = 0;
constexpr int32_t kStatusComplete = 1;
constexpr int32_t kStatusFirstBusy = 2, kStatusLastBusy = 4;
constexpr int32_t kStatusError = 5;
constexpr int32_t kStatusAborted = 64;

constexpr int32_t kResultNoRequest = -32;
constexpr int32_t kResultUnexpected = -25;
constexpr int32_t kResultTimedOut = -21;
constexpr int32_t kResultComplete = 0;

// Timer counts without progress before the wait gives up (about 20 s at the 1.28 us count of TCNT0).
constexpr uint32_t kTimeoutCounts = 0x00EE6B28;

constexpr uint32_t kFrameBytes = 28;   // r9..r14 and the return address

}  // namespace

// gdFsWaitCompleteReq: runs the file system's server until request `handle` leaves the busy states. Returns 0 when
// it completed, its error code when it failed (status 5 or 64), -32 when no request was running, -25 for any other
// state, and -21 when it stayed busy without progress for longer than the time-out. The time-out restarts whenever
// the request's progress word changes.
int32_t gd_fs_wait_complete_req(uint32_t handle) {
    GuestFrame frame(kFrameBytes);
    const GdFsRequest request(handle);
    uint32_t lastProgress = request.progress();
    uint32_t start = call_game<uint32_t>(kReadTimer);
    for (;;) {
        // The server entry is looked up afresh through the request every time.
        call_game(load<uint32_t>(load<uint32_t>(request.file_system() + kContextDevice) + kDeviceServer));
        const int32_t status = call_game<int32_t>(kGetStatus, handle);
        if (status == kStatusIdle) return kResultNoRequest;
        if (status == kStatusComplete) return kResultComplete;
        if (status >= kStatusFirstBusy && status <= kStatusLastBusy) {
            if (lastProgress != request.progress()) {
                start = call_game<uint32_t>(kReadTimer);
                lastProgress = request.progress();
            }
        } else if (status == kStatusError || status == kStatusAborted) {
            return request.error();
        } else {
            return kResultUnexpected;
        }
        const uint32_t now = call_game<uint32_t>(kReadTimer);
        if (call_game<uint32_t>(kCounterDelta, start, now) > kTimeoutCounts) return kResultTimedOut;
        loop_back_edge(0x0C021468);
    }
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C02144C, gdFsWaitCompleteReq, game::sdk::gd_fs_wait_complete_req)
