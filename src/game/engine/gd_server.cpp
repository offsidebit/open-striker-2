// The GD file system server: the per-frame entry the engine registers as a callback,
// and the poll that drives the disc device before the request state machine runs.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kServerPointer = 0x0C18A4F8;  // global holding the address of the server context
constexpr uint32_t kRequestStepAddress = 0x0C020166;  // request state machine (still generated)
constexpr uint32_t kBusy = 1;

// The file system server context. Only the fields used here are named.
class GdServer : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t device() const { return load<uint32_t>(at(12)); }           // device record, starts with its handlers
    uint32_t current_request() const { return load<uint32_t>(at(28)); }  // 0 when idle
    uint32_t busy() const { return load<uint32_t>(at(32)); }             // 1 while the request step runs
};

constexpr uint32_t kDevicePollHandler = 64;  // device handler table: poll entry

GdServer server() { return GdServer(load<uint32_t>(kServerPointer)); }

}  // namespace

// Lets the disc device do its own per-frame work, then advances the current request, if any.
// Returns what the last game function called returned.
uint32_t gdfs_server_poll() {
    uint32_t result;
    {
        GuestFrame frame(4);  // pr
        // The handler gets the caller's arguments untouched (the original passes them through).
        result = call_game<uint32_t>(load<uint32_t>(server().device() + kDevicePollHandler));
    }
    // The server pointer is read again: the device handler may have started a request.
    if (server().current_request() != 0) return tail_call_game<uint32_t>(kRequestStepAddress);
    return result;
}

// Per-frame server callback (registered with the server context as its argument). Does
// nothing while the request step is already running; the 1 it returns is the busy flag.
uint32_t gdfs_server_step(uint32_t context) {
    const uint32_t busy = GdServer(context).busy();
    if (busy == kBusy) return busy;
    return tail_call_game<uint32_t>(0x0C020D1E);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C020444, gdfs_server_step, game::engine::gdfs_server_step)
VS2_GAME_FUNCTION(0x0C020D1E, gdfs_server_poll, game::engine::gdfs_server_poll)
