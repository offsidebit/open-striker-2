// Sub-state dispatchers of the scene handlers. Each one runs on the scene context (the game's "current object"),
// looks up the scene's state record (+52), reads a number from it (the scene's sub-state, or the step within the
// match phase) and continues, as a tail call, into the handler its table lists for that number; the handler's
// result is the dispatcher's.
//
// The tables are consecutive runs of handler addresses in the game's data, several of them overlapping (a later
// table starting inside an earlier one). Every handler listed there takes only the context, so a dispatcher
// passes nothing else on.
//
// Two levels use them. match_state_dispatch runs the handler of the game phase (the s16 at +4 of the state record,
// set by match_set_phase; table 0C135124), and the phase handlers below pick the step within the phase (+6). In
// phase 3 (the match scene) match_dispatch_state runs the handler of the match scene's state (the s16 at +10; table
// 0C134590), and the state handlers below pick its sub-state (+14).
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

// Handler tables of the match scene's states (entry n of 0C134590), indexed by the sub-state.
constexpr uint32_t kNameEntryHandlers = 0x0C1345D0;    // state 0: name entry (hud_name_entry_setup / _frame)
constexpr uint32_t kMatchPlayHandlers = 0x0C1345F4;    // state 2: the match being played (kick-off, play, end)
constexpr uint32_t kTeamSelectHandlers = 0x0C1346A0;   // state 4: team selection (team_select_screen_step)
constexpr uint32_t kGroupStageHandlers = 0x0C1346B0;   // state 5: group stage (group_advance_cursor, group tables)
// Handler tables of the game phases (entry n of 0C135124), indexed by the step within the phase.
constexpr uint32_t kStartupHandlers = 0x0C135158;      // phase 0: memory card check, language pack, then phase 1
constexpr uint32_t kMatchHandlers = 0x0C135190;        // phase 3: the match scene (match_dispatch_state)
constexpr uint32_t kModeSelectHandlers = 0x0C1351B8;   // phase 7: game mode selection
constexpr uint32_t kMatchEntryHandlers = 0x0C1351C8;   // phase 10: memory card save, then the presentation code
constexpr uint32_t kSoftResetHandlers = 0x0C135208;    // phase 11: soft reset fade

void dispatch_name_entry(ContextPointer context) { dispatch(context, kNameEntryHandlers, kSubstateWord); }
void dispatch_match_play(ContextPointer context) { dispatch(context, kMatchPlayHandlers, kSubstateWord); }
void dispatch_team_select(ContextPointer context) { dispatch(context, kTeamSelectHandlers, kSubstateWord); }
void dispatch_group_stage(ContextPointer context) { dispatch(context, kGroupStageHandlers, kSubstateWord); }
void dispatch_startup_step(ContextPointer context) { dispatch(context, kStartupHandlers, kPhaseStepWord); }
void dispatch_match_step(ContextPointer context) { dispatch(context, kMatchHandlers, kPhaseStepWord); }
void dispatch_mode_select_step(ContextPointer context) { dispatch(context, kModeSelectHandlers, kPhaseStepWord); }
void dispatch_match_entry_step(ContextPointer context) { dispatch(context, kMatchEntryHandlers, kPhaseStepWord); }
void dispatch_soft_reset_step(ContextPointer context) { dispatch(context, kSoftResetHandlers, kPhaseStepWord); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0976EC, scene_name_entry_dispatch, game::gfx::dispatch_name_entry)
VS2_GAME_FUNCTION(0x0C097DEC, scene_match_play_dispatch, game::gfx::dispatch_match_play)
VS2_GAME_FUNCTION(0x0C098E16, scene_team_select_dispatch, game::gfx::dispatch_team_select)
VS2_GAME_FUNCTION(0x0C09927E, scene_group_stage_dispatch, game::gfx::dispatch_group_stage)
VS2_GAME_FUNCTION(0x0C0A4DB6, scene_startup_step_dispatch, game::gfx::dispatch_startup_step)
VS2_GAME_FUNCTION(0x0C0A6276, scene_match_step_dispatch, game::gfx::dispatch_match_step)
VS2_GAME_FUNCTION(0x0C0A6868, scene_mode_select_step_dispatch, game::gfx::dispatch_mode_select_step)
VS2_GAME_FUNCTION(0x0C0A767C, scene_match_entry_step_dispatch, game::gfx::dispatch_match_entry_step)
VS2_GAME_FUNCTION(0x0C0A8336, scene_soft_reset_step_dispatch, game::gfx::dispatch_soft_reset_step)
