// Resetting a slot array through util_clear_slots.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {
// The original also fills a table of 2 x 33 entries on its stack, which nothing reads.
void util_reset_slots(uint32_t slots) { call::util_clear_slots(slots); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0CBF40, util_reset_slots, game::engine::util_reset_slots)
