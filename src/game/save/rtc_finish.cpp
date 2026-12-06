// The clock's shutdown (the counterpart of rtc_init, save/clock.cpp): forgets the cached clock value and removes
// the tick callback rtc_init registered.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {

// rtc_clear_cached_seconds_and_tail_call: zeroes the last clock value in seconds (0C1AB6B0), then continues into
// util_cb_remove_masked (a tail call) with the tick callback's handle from 0C1AB6B8; returns its status.
uint32_t rtc_finish() {
    constexpr uint32_t kRtcLastSeconds = 0x0C1AB6B0;   // word: last clock value in seconds
    constexpr uint32_t kTickHandle = 0x0C1AB6B8;       // word: the handle rtc_init got for its tick callback
    constexpr uint32_t kRemoveCallback = 0x0C022368;   // util_cb_remove_masked(handle)
    store<uint32_t>(kRtcLastSeconds, 0);
    return tail_call_game<uint32_t>(kRemoveCallback, load<uint32_t>(kTickHandle));
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0237CE, rtc_clear_cached_seconds_and_tail_call, game::save::rtc_finish)
