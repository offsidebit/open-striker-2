// The AI tick of one controlled player (called from the per-controller update at 0C0E6750). The controller's first
// word is the player record; +12 indexes the context's step table and +1052 points to the AI state record that the
// action steps fill in. Unless the step selection or the current step's check reports something, the tick re-rates
// the team's aggression and runs the action steps in their fixed order.
#include "abi.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kControllerPlayer = 0;     // word: the player record
constexpr uint32_t kControllerStep = 12;      // s8: index into the context's step records
constexpr uint32_t kControllerState = 1052;   // word: the AI state record
constexpr uint32_t kContextSteps = 100;       // context: one step record word per index
constexpr uint32_t kStateRankLevel = 1;       // AI state: u8, the team's aggression level

}  // namespace

// ai_player_tick @0C07C608. The state record pointer is re-read for every step (a step may replace it); the level
// byte goes to the record that was current before the rank was computed. The last step is a tail call.
void ai_player_tick(uint32_t controller, ContextPointer context) {
    const uint32_t player = load<uint32_t>(controller + kControllerPlayer);
    {
        GuestFrame frame(16);   // three saved registers and the return address
        if (call::ai_step_select_refresh(controller) != 0) return;
        const int32_t stepIndex = load<int8_t>(controller + kControllerStep);
        const uint32_t step = load<uint32_t>(context.address + kContextSteps + 4 * static_cast<uint32_t>(stepIndex));
        if (call::ai_step_apply_entry(step, player) != 0) return;

        const uint32_t levelByte = load<uint32_t>(controller + kControllerState) + kStateRankLevel;
        store<uint8_t>(levelByte, static_cast<uint8_t>(call::ai_adjusted_rank_level(player)));
        call::ai_lookup_state_triple(load<uint32_t>(controller + kControllerState), player);
        call::ai_select_action(load<uint32_t>(controller + kControllerState), player);
        call::ai_action_pick_heading(load<uint32_t>(controller + kControllerState), player);
    }
    call::ai_store_rounded_angle.tail(load<uint32_t>(controller + kControllerState), player);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07C608, ai_player_tick, game::player::ai_player_tick)
