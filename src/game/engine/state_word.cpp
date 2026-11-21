// Resetting a HUD element record to its first state.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kStateStep = 0x0C093C18;  // the record's state machine step (still generated)

}  // namespace

// Sets the record's state byte to 0 and runs one step of its state machine (tail call).
void util_clear_state_word(uint32_t record) {
    store<uint8_t>(record, 0);
    tail_call_game(kStateStep, record);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C092FD0, util_clear_state_word, game::engine::util_clear_state_word)
