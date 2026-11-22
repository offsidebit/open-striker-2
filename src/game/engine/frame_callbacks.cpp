// The per-frame callback lists: running one list and the timed run of list 0 with the optional frame hook.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCallbackHeads = 0x0C1AA948;        // 13 list heads (see system.cpp)
constexpr uint32_t kHardwareCounter = 0xFF100008;      // sampled before and after the callbacks
constexpr uint32_t kCounterBefore = 0x0C1AA938;
constexpr uint32_t kCounterAfter = 0x0C1AA93C;
constexpr uint32_t kFrameHook = 0x0C1AB680;            // word: optional function run after list 0

}  // namespace

// Runs every callback of list `index`: function at +0 called with the node's
// +8 word. The next pointer is read after the call, so a callback may unlink
// its own node's successor.
void callback_run_list(uint32_t index) {
    GuestFrame frame(8);  // saved r14 and pr
    uint32_t node = load<uint32_t>(kCallbackHeads + 4 * index);
    while (node != 0) {
        const CallbackNode callback(node);
        const uint32_t function = callback.function();
        const uint32_t argument = callback.argument();
        call_game<void>(function, argument, ContextPointer{node});
        node = callback.next();
    }
}

// Samples the hardware counter, runs callback list 0 and the optional frame
// hook, then samples the counter again. Returns 0.
int run_frame_callbacks_timed() {
    GuestFrame frame(8);  // saved r14 and pr
    store<uint32_t>(kCounterBefore, load<uint32_t>(kHardwareCounter));
    callback_run_list(0);
    const uint32_t hook = load<uint32_t>(kFrameHook);
    if (hook != 0)
        call_game<void>(hook, 0u, ContextPointer{hook});  // no arguments (r4 unspecified); the original has r14 = hook
    store<uint32_t>(kCounterAfter, load<uint32_t>(kHardwareCounter));
    return 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C021FFA, util_cb_run_list, game::engine::callback_run_list)
VS2_GAME_FUNCTION(0x0C022140, sys_run_frame_callback_timed, game::engine::run_frame_callbacks_timed)
