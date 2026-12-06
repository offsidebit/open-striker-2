// The difference of two readings of the timer counter (tmr_read_counter0, engine/system.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// tmr_read_counter0_diff: later - earlier, wrapping like the 32-bit subtraction it is.
uint32_t timer_counter_difference(uint32_t later, uint32_t earlier) { return later - earlier; }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C031D32, tmr_read_counter0_diff, game::engine::timer_counter_difference)
