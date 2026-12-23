// Functions of src/game/player/events that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// corner_setup.cpp
namespace vs2::game::player {
void set_piece_setup_corner(uint32_t event, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F00C8, game::player::set_piece_setup_corner> set_piece_setup_corner{};
}  // namespace vs2::game::call

// event_begin.cpp
namespace vs2::game::player {
void ai_event_begin(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E5B16, game::player::ai_event_begin> ai_event_begin{};
}  // namespace vs2::game::call

// events.cpp
namespace vs2::game::player {
uint32_t player_select_target_obj(uint32_t player, uint32_t /*unused*/, uint32_t record, ContextPointer context);
void player_handle_team_event_latch(uint32_t record, uint32_t mode, ContextPointer context);
void player_card_check(uint32_t record, ContextPointer context);
void player_set_action_target(uint32_t record, uint32_t a, uint32_t b, uint32_t c, ContextPointer context);
void player_apply_action_slots(uint32_t record, ContextPointer context);
void player_event_queue_push_rev(uint32_t player, uint32_t code, float valueA, float valueB, ContextPointer context);
void player_queue_event9_if_needed(uint32_t team_slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EE470, game::player::player_select_target_obj> player_select_target_obj{};
inline constexpr GameFunction<0x0C0FD994, game::player::player_handle_team_event_latch> player_handle_team_event_latch{};
inline constexpr GameFunction<0x0C0FDC32, game::player::player_card_check> player_card_check{};
inline constexpr GameFunction<0x0C10224E, game::player::player_set_action_target> player_set_action_target{};
inline constexpr GameFunction<0x0C10235A, game::player::player_apply_action_slots> player_apply_action_slots{};
inline constexpr GameFunction<0x0C102AB6, game::player::player_event_queue_push_rev> player_event_queue_push_rev{};
inline constexpr GameFunction<0x0C1059D4, game::player::player_queue_event9_if_needed> player_queue_event9_if_needed{};
}  // namespace vs2::game::call

// free_kick_wall.cpp
namespace vs2::game::player {
void set_piece_form_wall(uint32_t scan, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F3B20, game::player::set_piece_form_wall> set_piece_form_wall{};
}  // namespace vs2::game::call

// lists.cpp
namespace vs2::game::player {
int32_t player_vis_check_gate(uint32_t match);
int32_t player_role_check_0x11(uint32_t player, ContextPointer context);
int32_t player_check_match_owner(ContextPointer context);
int32_t player_list_a_index_of_player(uint32_t playerIndex, ContextPointer context);
int32_t player_list_b_index_of_player(uint32_t playerIndex, ContextPointer context);
int32_t player_list_a_first_byte(uint32_t playerIndex, ContextPointer context);
int32_t player_get_field78_inactive(uint32_t player, ContextPointer context);
int32_t player_get_field78_active(uint32_t player, ContextPointer context);
void player_reset_move_state(uint32_t player, ContextPointer context);
void player_event_queue_clamp(int32_t count);
void player_event_queue2_clamp(int32_t count);
int32_t player_kind_flag_test(uint32_t kind, uint32_t flags);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E12BC, game::player::player_vis_check_gate> player_vis_check_gate{};
inline constexpr GameFunction<0x0C0E4B7C, game::player::player_role_check_0x11> player_role_check_0x11{};
inline constexpr GameFunction<0x0C0E4BD8, game::player::player_check_match_owner> player_check_match_owner{};
inline constexpr GameFunction<0x0C0E511E, game::player::player_list_a_index_of_player> player_list_a_index_of_player{};
inline constexpr GameFunction<0x0C0E5198, game::player::player_list_b_index_of_player> player_list_b_index_of_player{};
inline constexpr GameFunction<0x0C0E51EA, game::player::player_list_a_first_byte> player_list_a_first_byte{};
inline constexpr GameFunction<0x0C0E52A4, game::player::player_get_field78_inactive> player_get_field78_inactive{};
inline constexpr GameFunction<0x0C0E52C2, game::player::player_get_field78_active> player_get_field78_active{};
inline constexpr GameFunction<0x0C0E6A66, game::player::player_reset_move_state> player_reset_move_state{};
inline constexpr GameFunction<0x0C10296A, game::player::player_event_queue_clamp> player_event_queue_clamp{};
inline constexpr GameFunction<0x0C104CC0, game::player::player_event_queue2_clamp> player_event_queue2_clamp{};
inline constexpr GameFunction<0x0C10A056, game::player::player_kind_flag_test> player_kind_flag_test{};
}  // namespace vs2::game::call

// nearest_pairing.cpp
namespace vs2::game::player {
void player_pair_nearest_players(uint32_t scan, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F205E, game::player::player_pair_nearest_players> player_pair_nearest_players{};
}  // namespace vs2::game::call

// penalty_setup.cpp
namespace vs2::game::player {
void penalty_setup(uint32_t action, ContextPointer context);
void penalty_place(uint32_t action, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F441E, game::player::penalty_setup> player_penalty_setup{};
inline constexpr GameFunction<0x0C0F4646, game::player::penalty_place> player_penalty_place{};
}  // namespace vs2::game::call

// push.cpp
namespace vs2::game::player {
void player_list_insert_unique(uint32_t team, uint32_t player);
void player_event_queue_push(uint32_t player, uint32_t code, ContextPointer context);
void player_event_queue_push_ex(uint32_t player, uint32_t code, uint32_t word, ContextPointer context);
void player_queue_state_event(uint32_t player, int32_t mode, ContextPointer context);
void player_event_queue2_push(uint32_t player, uint32_t code, ContextPointer context);
void player_event_queue2_push_ex(uint32_t player, uint32_t code, uint32_t word, ContextPointer context);
void player_event_queue2_push_values(uint32_t player, uint32_t code, float valueA, float valueB,
                                     ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10256C, game::player::player_list_insert_unique> player_list_insert_unique{};
inline constexpr GameFunction<0x0C10297A, game::player::player_event_queue_push> player_event_queue_push{};
inline constexpr GameFunction<0x0C102A20, game::player::player_event_queue_push_ex> player_event_queue_push_ex{};
inline constexpr GameFunction<0x0C1040BA, game::player::player_queue_state_event> player_queue_state_event{};
inline constexpr GameFunction<0x0C104CD0, game::player::player_event_queue2_push> player_event_queue2_push{};
inline constexpr GameFunction<0x0C104D78, game::player::player_event_queue2_push_ex> player_event_queue2_push_ex{};
inline constexpr GameFunction<0x0C104E0E, game::player::player_event_queue2_push_values> player_event_queue2_push_values{};
}  // namespace vs2::game::call

// queue.cpp
namespace vs2::game::player {
void team_queue_lead_events(uint32_t team_index, ContextPointer context);
void team_queue_entry_events(uint32_t team_index, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1054D8, game::player::team_queue_lead_events> team_queue_lead_events{};
inline constexpr GameFunction<0x0C105606, game::player::team_queue_entry_events> team_queue_entry_events{};
}  // namespace vs2::game::call

// rank_keys.cpp
namespace vs2::game::player {
void fill_rank_keys(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FDA5C, game::player::fill_rank_keys> player_update_meter_random{};
}  // namespace vs2::game::call

// set_piece.cpp
namespace vs2::game::player {
void player_set_piece_setup_second_kind(uint32_t piece, ContextPointer context);
void player_set_piece_setup(uint32_t piece, ContextPointer context);
void player_set_piece_points(uint32_t piece, uint32_t player, ContextPointer context);
void player_set_piece_points_second_kind(uint32_t piece, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EF78C, game::player::player_set_piece_setup_second_kind> player_set_piece_setup_second_kind{};
inline constexpr GameFunction<0x0C0EFBF4, game::player::player_set_piece_setup> player_set_piece_setup{};
inline constexpr GameFunction<0x0C0EFDF0, game::player::player_set_piece_points> player_set_piece_points{};
inline constexpr GameFunction<0x0C0F0418, game::player::player_set_piece_points_second_kind> player_set_piece_points_second_kind{};
}  // namespace vs2::game::call

// set_piece_update.cpp
namespace vs2::game::player {
void set_piece_update_actions(uint32_t scan, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F2A88, game::player::set_piece_update_actions> set_piece_update_actions{};
}  // namespace vs2::game::call

// setup.cpp
namespace vs2::game::player {
void ai_apply_level_table(uint32_t ai, ContextPointer context);
void ai_event_mode1_setup(uint32_t ai, ContextPointer context);
void ai_event_mode3_setup(uint32_t ai, ContextPointer context);
void ai_event_mode5_setup(uint32_t ai, ContextPointer context);
void ai_event_mode7_setup(uint32_t ai, ContextPointer context);
void ai_event_mode4_setup(uint32_t ai, ContextPointer context);
void ai_event_reset_state(uint32_t ai, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E5516, game::player::ai_apply_level_table> ai_apply_level_table{};
inline constexpr GameFunction<0x0C0E56CE, game::player::ai_event_mode1_setup> ai_event_mode1_setup{};
inline constexpr GameFunction<0x0C0E57B8, game::player::ai_event_mode3_setup> ai_event_mode3_setup{};
inline constexpr GameFunction<0x0C0E58F8, game::player::ai_event_mode5_setup> ai_event_mode5_setup{};
inline constexpr GameFunction<0x0C0E5A40, game::player::ai_event_mode7_setup> ai_event_mode7_setup{};
inline constexpr GameFunction<0x0C0E5BD8, game::player::ai_event_mode4_setup> ai_event_mode4_setup{};
inline constexpr GameFunction<0x0C0E5D48, game::player::ai_event_reset_state> ai_event_reset_state{};
}  // namespace vs2::game::call

// shootout_panel.cpp
namespace vs2::game::player {
void shootout_draw_panel(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F4A92, game::player::shootout_draw_panel> pk_shootout_draw_panel{};
}  // namespace vs2::game::call

// spot_clearance.cpp
namespace vs2::game::player {
void set_piece_clear_spot_area(uint32_t event, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F1BFC, game::player::set_piece_clear_spot_area> set_piece_clear_spot_area{};
}  // namespace vs2::game::call

// target_events.cpp
namespace vs2::game::player {
void team_queue_target_events(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1056E8, game::player::team_queue_target_events> team_queue_target_events{};
}  // namespace vs2::game::call

// team_action_points.cpp
namespace vs2::game::player {
void action_assign_points(uint32_t action, uint32_t player, ContextPointer context);
void action_support_point(uint32_t action, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F32A8, game::player::action_assign_points> player_action_assign_points{};
inline constexpr GameFunction<0x0C0F3774, game::player::action_support_point> player_action_support_point{};
}  // namespace vs2::game::call

// team_event_codes.cpp
namespace vs2::game::player {
void push_pending_codes_active(uint32_t side, ContextPointer context);
void push_pending_codes_all(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B7DDA, game::player::push_pending_codes_active> player_event_queue_push_step{};
inline constexpr GameFunction<0x0C0B7EE8, game::player::push_pending_codes_all> player_event_queue_push_alt{};
}  // namespace vs2::game::call
