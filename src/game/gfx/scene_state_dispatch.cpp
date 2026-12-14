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

// Handler tables of the match scene's states (entry n of 0C134590), indexed by the sub-state.
constexpr uint32_t kBracketHandlers = 0x0C134690;          // state 6: knockout bracket (bracket_screen_run)
constexpr uint32_t kModelRingHandlers = 0x0C134648;        // state 9: model-ring selection (model_ring_select_step)
constexpr uint32_t kMatchIntroHandlers = 0x0C134724;       // state 10: pre-match intro (match_intro_screen_step)
constexpr uint32_t kMatchPostHandlers = 0x0C134714;        // after the match: fade, panels, card sync
constexpr uint32_t kRatingScreenHandlers = 0x0C134734;     // state 11: rating screen (rating_screen_draw)
constexpr uint32_t kSessionSlotHandlers = 0x0C134680;      // state 7: session slot screen (session_scene.cpp)
constexpr uint32_t kSessionRoundHandlers = 0x0C1346CC;     // state 8: session round and match setup (session_scene.cpp)
// Handler table of game phase 8 (entry 8 of 0C135124), indexed by the step within the phase.
constexpr uint32_t kSavedGoalsHandlers = 0x0C1351F8;  // phase 8: saved goals viewer (vmu_saved_goals_screen_step)

void dispatch_model_ring_select(ContextPointer context) { dispatch(context, kModelRingHandlers, kSubstateWord); }
void dispatch_bracket(ContextPointer context) { dispatch(context, kBracketHandlers, kSubstateWord); }
void dispatch_match_intro(ContextPointer context) { dispatch(context, kMatchIntroHandlers, kSubstateWord); }
void dispatch_match_post(ContextPointer context) { dispatch(context, kMatchPostHandlers, kSubstateWord); }
void dispatch_rating_screen(ContextPointer context) { dispatch(context, kRatingScreenHandlers, kSubstateWord); }
void dispatch_saved_goals_step(ContextPointer context) { dispatch(context, kSavedGoalsHandlers, kPhaseStepWord); }
void dispatch_session_slots(ContextPointer context) { dispatch(context, kSessionSlotHandlers, kSubstateWord); }
void dispatch_session_round(ContextPointer context) { dispatch(context, kSessionRoundHandlers, kSubstateWord); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C098894, scene_model_ring_select_dispatch, game::gfx::dispatch_model_ring_select)
VS2_GAME_FUNCTION(0x0C098B16, scene_bracket_dispatch, game::gfx::dispatch_bracket)
VS2_GAME_FUNCTION(0x0C09A52E, scene_match_intro_dispatch, game::gfx::dispatch_match_intro)
VS2_GAME_FUNCTION(0x0C09A604, scene_rating_screen_dispatch, game::gfx::dispatch_rating_screen)
VS2_GAME_FUNCTION(0x0C0A7F7E, scene_saved_goals_step_dispatch, game::gfx::dispatch_saved_goals_step)
VS2_GAME_FUNCTION(0x0C098984, scene_bracket_dispatch_table_jump, game::gfx::dispatch_session_slots)
VS2_GAME_FUNCTION(0x0C0996D6, scene_match_intro_dispatch_table, game::gfx::dispatch_session_round)
VS2_GAME_FUNCTION(0x0C09A17A, scene_match_post_table_jump, game::gfx::dispatch_match_post)
