// Entry points into the HUD display state machine: the jump stub that continues into the state step, and the reset of
// a display record to its first state.
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kStateStep = 0x0C093C18;  // the record's state machine step (still generated)

}  // namespace

// Continues into the display-state step of the HUD (hud_display_state_step), which takes the display record in the
// first argument; a tail call, so the step returns straight to our caller.
void jump_to_hud_display_state_step(uint32_t display) { tail_call_game(0x0C093C18, display); }

// Sets the record's state byte to 0 and runs one step of its state machine (tail call).
void util_clear_state_word(uint32_t record) {
    store<uint8_t>(record, 0);
    tail_call_game(kStateStep, record);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C092FCC, hud_display_state_step_thunk, game::hud::jump_to_hud_display_state_step)
VS2_GAME_FUNCTION(0x0C092FD0, util_clear_state_word, game::hud::util_clear_state_word)
