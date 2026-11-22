// More sub-state dispatchers of the scene handlers, of the same kind as the ones in scene_substate_dispatch.cpp:
// each runs on the scene context (the game's "current object"), reads the number the scene's state record (+52)
// holds in one of its halfwords and continues, as a tail call, into the handler its table lists for that number.
// Nothing but the context is passed on, so the handler sees the registers the caller left.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kStateRecord = 52;    // u32 of the scene context: its state record
constexpr uint32_t kSubstateWord = 14;   // s16 of the state record: the sub-state
constexpr uint32_t kPhaseStepWord = 6;   // s16 of the state record: the step within the match phase

// Continues into entry `field` (an s16 of the state record) of the handler table `table`.
void dispatch(ContextPointer context, uint32_t table, uint32_t field) {
    const uint32_t state = load<uint32_t>(context.address + kStateRecord);
    const int32_t index = load<int16_t>(state + field);
    tail_call_game(load<uint32_t>(table + 4 * static_cast<uint32_t>(index)));
}

}  // namespace

void scene_dispatch_098894(ContextPointer context) { dispatch(context, 0x0C134648, kSubstateWord); }
void scene_dispatch_098b16(ContextPointer context) { dispatch(context, 0x0C134690, kSubstateWord); }
void scene_dispatch_09a52e(ContextPointer context) { dispatch(context, 0x0C134724, kSubstateWord); }
void scene_dispatch_09a604(ContextPointer context) { dispatch(context, 0x0C134734, kSubstateWord); }
void scene_dispatch_0a7f7e(ContextPointer context) { dispatch(context, 0x0C1351F8, kPhaseStepWord); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C098894, scene_substate_jump_098894, game::gfx::scene_dispatch_098894)
VS2_GAME_FUNCTION(0x0C098B16, scene_substate_jump_098b16, game::gfx::scene_dispatch_098b16)
VS2_GAME_FUNCTION(0x0C09A52E, scene_substate_jump_09a52e, game::gfx::scene_dispatch_09a52e)
VS2_GAME_FUNCTION(0x0C09A604, scene_substate_jump_09a604, game::gfx::scene_dispatch_09a604)
VS2_GAME_FUNCTION(0x0C0A7F7E, scene_phase_step_jump_0a7f7e, game::gfx::scene_dispatch_0a7f7e)
