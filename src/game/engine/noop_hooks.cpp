// Empty and constant-result functions the game binds to its unused callback slots.
#include <cstdint>
#include "abi.h"

namespace vs2::game::engine {
void do_nothing() {}

int return_one() { return 1; }

void empty_function() {}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0765C6, game_main_loop_late_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C07F8E8, match_state_dispatch_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C08CE3A, hud_main_draw_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C09A954, util_return_stub, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C0A83FA, match_step_dispatch_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B84, match_event_track_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B94, match_scene_setup_players_hook_a_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B9C, goal_net_update_hook_a_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BA4, effect_record_reset_before_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BA8, effect_record_reset_after_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB0, match_scene_step_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB4, mode_reset_to_phase_0_hook_a_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB8, match_setup_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BBC, mode_reset_to_phase_0_hook_b_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BC0, match_slot_role_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BCC, mode_entry_state_before_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BD4, match_scene_setup_players_hook_b_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BE4, hud_panel_slots_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BF0, hud_panel_slot_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C30, pk_shootout_result_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C28, hud_team_score_digits_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C40, match_countdown_tick_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C44, scene_fade_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C5C, goal_net_update_hook_b_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C058AC0, util_noop_3, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C076558, game_main_loop_early_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C0767F6, snd_noop_return, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C07F8E4, match_init_hook_noop, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C05AB60, util_return_one, game::engine::return_one)
VS2_GAME_FUNCTION(0x0C041150, util_noop, game::engine::empty_function)
VS2_GAME_FUNCTION(0x0C04C0FA, util_noop_hook, game::engine::empty_function)
VS2_GAME_FUNCTION(0x0C052038, sys_noop_hook, game::engine::empty_function)
