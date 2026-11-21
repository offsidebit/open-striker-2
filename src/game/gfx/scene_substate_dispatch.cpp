// Sub-state dispatchers of the scene handlers. Each one runs on the scene context (the game's "current object"),
// looks up the scene's state record (+52), reads a number from it (the scene's sub-state, or the step within the
// match phase) and continues, as a tail call, into the handler its table lists for that number; the handler's
// result is the dispatcher's.
//
// The tables are consecutive runs of handler addresses in the game's data, several of them overlapping (a later
// table starting inside an earlier one). Every handler listed there takes only the context, so a dispatcher
// passes nothing else on.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kStateRecord = 52;      // u32 of the scene context: its state record
constexpr uint32_t kSubstateWord = 14;     // s16 of the state record: the sub-state
constexpr uint32_t kPhaseStepWord = 6;     // s16 of the state record: the step within the match phase (the
                                           // phase is at +4; match_set_phase resets the step to 0)

// Continues into entry `field` (an s16 of the state record) of the handler table `table`.
void dispatch(ContextPointer context, uint32_t table, uint32_t field) {
    const uint32_t state = load<uint32_t>(context.address + kStateRecord);
    const int32_t index = load<int16_t>(state + field);
    tail_call_game(load<uint32_t>(table + 4 * static_cast<uint32_t>(index)));
}

}  // namespace

void scene_dispatch_0976ec(ContextPointer context) { dispatch(context, 0x0C1345D0, kSubstateWord); }
void scene_dispatch_097dec(ContextPointer context) { dispatch(context, 0x0C1345F4, kSubstateWord); }
void scene_dispatch_098e16(ContextPointer context) { dispatch(context, 0x0C1346A0, kSubstateWord); }
void scene_dispatch_09927e(ContextPointer context) { dispatch(context, 0x0C1346B0, kSubstateWord); }
void scene_dispatch_0a4db6(ContextPointer context) { dispatch(context, 0x0C135158, kPhaseStepWord); }
void scene_dispatch_0a6276(ContextPointer context) { dispatch(context, 0x0C135190, kPhaseStepWord); }
void scene_dispatch_0a6868(ContextPointer context) { dispatch(context, 0x0C1351B8, kPhaseStepWord); }
void scene_dispatch_0a767c(ContextPointer context) { dispatch(context, 0x0C1351C8, kPhaseStepWord); }
void scene_dispatch_0a8336(ContextPointer context) { dispatch(context, 0x0C135208, kPhaseStepWord); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0976EC, scene_substate_jump_0976ec, game::gfx::scene_dispatch_0976ec)
VS2_GAME_FUNCTION(0x0C097DEC, scene_substate_jump_hot_097dec, game::gfx::scene_dispatch_097dec)
VS2_GAME_FUNCTION(0x0C098E16, scene_substate_jump_098e16, game::gfx::scene_dispatch_098e16)
VS2_GAME_FUNCTION(0x0C09927E, scene_substate_jump_09927e, game::gfx::scene_dispatch_09927e)
VS2_GAME_FUNCTION(0x0C0A4DB6, scene_substate_jump_0a4db6, game::gfx::scene_dispatch_0a4db6)
VS2_GAME_FUNCTION(0x0C0A6276, scene_substate_jump_hot_0a6276, game::gfx::scene_dispatch_0a6276)
VS2_GAME_FUNCTION(0x0C0A6868, scene_substate_jump_0a6868, game::gfx::scene_dispatch_0a6868)
VS2_GAME_FUNCTION(0x0C0A767C, scene_substate_jump_0a767c, game::gfx::scene_dispatch_0a767c)
VS2_GAME_FUNCTION(0x0C0A8336, scene_substate_jump_0a8336, game::gfx::scene_dispatch_0a8336)
