// The game's hardware shutdown: closes the open disc file and the disc device, waits for the memory cards to go
// idle, flushes the last frames, stops the hardware (syHwFinish) and leaves through sys_set_cache_mode in the
// uncached mirror with interrupts masked to level 14.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "match/functions.h"
#include "save/functions.h"
#include "sdk/functions.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCurrentFile = 0x0C021E78;           // gd_dev_call_30(): the open file handle, 0 if none
constexpr uint32_t kCloseDevice = 0x0C021DA6;           // gd_dev_call_14_and_clear_current()
constexpr uint32_t kSetCacheMode = 0x0C02250C;          // sys_set_cache_mode(mode)
constexpr uint32_t kUncachedMirror = 0xA0000000;        // P2

}  // namespace

// engine_close_gd_file_chain.
void shutdown_hardware() {
    constexpr uint32_t kFinalLevel = 14;
    {
        GuestFrame frame(8);   // saved r13 and pr
        const uint32_t file = call_game<uint32_t>(kCurrentFile);
        if (file != 0) {
            call::gdfs_start_request_with_timer_and_wait(file);
            call::gdFsClose(file);
        }
        call_game(kCloseDevice);
        call::engine_gd_sys_call_thunk();
        call::option_clear_handle();
        call::rtc_clear_cached_seconds_and_tail_call();
        call::gfx_flush_frame();
        call::gfx_flush_frame();
        call::engine_empty_hook_frame();
        call::gfx_flush_frame();
        call::gfx_flush_frame();
        call::gfx_forward_global_strip_context_to_submit();
        call::syHwFinish();
        set_interrupt_mask(kFinalLevel);
    }
    tail_call_game(kUncachedMirror | kSetCacheMode, 0u);
}

// engine_gd_sys_call_thunk: retries vmu_shutdown_if_all_slots_idle until it succeeds (returns 0).
void wait_cards_idle_and_shut_down() {
    GuestFrame frame(8);   // saved r13 and pr
    while (static_cast<uint32_t>(call::vmu_shutdown_if_all_slots_idle()) != 0) loop_back_edge(0x0C121F78);
}

// engine_empty_hook_frame / engine_hw_finish_hook_empty: hooks with no body.
void shutdown_hook() {}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D948, engine_close_gd_file_chain, game::engine::shutdown_hardware)
VS2_GAME_FUNCTION(0x0C121F72, engine_gd_sys_call_thunk, game::engine::wait_cards_idle_and_shut_down)
VS2_GAME_FUNCTION(0x0C0495CA, engine_empty_hook_frame, game::engine::shutdown_hook)
VS2_GAME_FUNCTION(0x0C05203C, engine_hw_finish_hook_empty, game::engine::shutdown_hook)
