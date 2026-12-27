// Functions of src/game/player/team that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"

// action_code.cpp
namespace vs2::game::player {
void team_dispatch_focus_decision(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B7D8E, game::player::team_dispatch_focus_decision> team_dispatch_focus_decision{};
}  // namespace vs2::game::call

// action_code_requests.cpp
namespace vs2::game::player {
int32_t try_request_action_30_31(uint32_t code, ContextPointer context);
int32_t try_request_action_29(uint32_t code, ContextPointer context);
int32_t try_request_action_23(uint32_t code, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B5E24, game::player::try_request_action_30_31> player_try_request_action_30_31{};
inline constexpr GameFunction<0x0C0B6004, game::player::try_request_action_29> player_try_request_action_29{};
inline constexpr GameFunction<0x0C0B6196, game::player::try_request_action_23> player_try_request_action_23{};
}  // namespace vs2::game::call

// action_code_steps.cpp
namespace vs2::game::player {
int32_t team_rand_pick_step(ContextPointer context);
int32_t team_fallback_action_code(ContextPointer context);
void team_action_collect_request(uint32_t player, uint32_t side, ContextPointer context);
void team_action_request_23_step(uint32_t code, ContextPointer context);
int32_t team_action_30_31_step(uint32_t side, uint32_t code, ContextPointer context);
int32_t team_action_code_allowed(uint32_t code, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B9C2C, game::player::team_rand_pick_step> team_rand_pick_step{};
inline constexpr GameFunction<0x0C0B9CB2, game::player::team_fallback_action_code> team_fallback_action_code{};
inline constexpr GameFunction<0x0C0BAC00, game::player::team_action_collect_request> team_action_collect_request{};
inline constexpr GameFunction<0x0C0BACF8, game::player::team_action_request_23_step> team_action_request_23_step{};
inline constexpr GameFunction<0x0C0BB574, game::player::team_action_30_31_step> team_action_30_31_step{};
inline constexpr GameFunction<0x0C0BB70C, game::player::team_action_code_allowed> team_action_code_allowed{};
}  // namespace vs2::game::call

// action_targets.cpp
namespace vs2::game::player {
void team_update_action_targets(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C101E40, game::player::team_update_action_targets> team_update_action_targets{};
}  // namespace vs2::game::call

// appearance.cpp
namespace vs2::game::player {
void refresh_team_appearance(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C095324, game::player::refresh_team_appearance> player_refresh_team_appearance{};
}  // namespace vs2::game::call

// attacker_marks.cpp
namespace vs2::game::player {
void team_assign_attacker_marks(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10140C, game::player::team_assign_attacker_marks> team_assign_attacker_marks{};
}  // namespace vs2::game::call

// attempt_commit.cpp
namespace vs2::game::player {
void player_commit_attempt(uint32_t player, uint32_t result, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F49EA, game::player::player_commit_attempt> player_commit_attempt{};
}  // namespace vs2::game::call

// axis.cpp
namespace vs2::game::player {
void team_role_axis_means(uint32_t team, float& outA, float& outB, float& outC, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C101C9E, game::player::team_role_axis_means> team_role_axis_means{};
}  // namespace vs2::game::call

// codes.cpp
namespace vs2::game::player {
void team_update_codes(uint32_t team, ContextPointer context);
void team_update_role_codes(uint32_t team, ContextPointer context);
void team_choose_marked_pair(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C100848, game::player::team_update_codes> team_update_codes{};
inline constexpr GameFunction<0x0C100B2C, game::player::team_update_role_codes> team_update_role_codes{};
inline constexpr GameFunction<0x0C100DB2, game::player::team_choose_marked_pair> team_choose_marked_pair{};
}  // namespace vs2::game::call

// cut_point.cpp
namespace vs2::game::player {
void team_cut_point(uint32_t out, uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C105A2C, game::player::team_cut_point> team_cut_point{};
}  // namespace vs2::game::call

// formation.cpp
namespace vs2::game::player {
void team_choose_formation(uint32_t team, ContextPointer context);
void team_setup_formation(uint32_t team, ContextPointer context);
void team_apply_kit_colors(uint32_t team);
void team_assign_slot_codes(uint32_t team, ContextPointer context);
void team_assign_positions(uint32_t team, ContextPointer context);
void team_fill_formation_cells(uint32_t team);
void team_set_formation_rows(uint32_t team);
void team_copy_formation_bytes(uint32_t team);
void team_reset_slot_fields(uint32_t team);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FDC98, game::player::team_choose_formation> team_choose_formation{};
inline constexpr GameFunction<0x0C0FDD30, game::player::team_setup_formation> team_setup_formation{};
inline constexpr GameFunction<0x0C0FDE2A, game::player::team_apply_kit_colors> team_apply_kit_colors{};
inline constexpr GameFunction<0x0C0FE61E, game::player::team_assign_slot_codes> team_assign_slot_codes{};
inline constexpr GameFunction<0x0C0FE676, game::player::team_assign_positions> team_assign_positions{};
inline constexpr GameFunction<0x0C0FEBB6, game::player::team_fill_formation_cells> team_fill_formation_cells{};
inline constexpr GameFunction<0x0C0FEC3C, game::player::team_set_formation_rows> team_set_formation_rows{};
inline constexpr GameFunction<0x0C0FEF1A, game::player::team_copy_formation_bytes> team_copy_formation_bytes{};
inline constexpr GameFunction<0x0C0FF05C, game::player::team_reset_slot_fields> team_reset_slot_fields{};
}  // namespace vs2::game::call

// holder.cpp
namespace vs2::game::player {
void team_follow_active_slot(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FF6E6, game::player::team_follow_active_slot> team_follow_active_slot{};
}  // namespace vs2::game::call

// level_ranking.cpp
namespace vs2::game::player {
// A word per player of both teams, the players in some order.
struct TeamLists {
    uint32_t of[2][11];
};
void team_rank_players_by_level(TeamLists& ids, TeamLists& scores, ContextPointer context);
void player_update_all(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C13D8, game::player::team_rank_players_by_level> team_rank_players_by_level{};
inline constexpr GameFunction<0x0C0C1B90, game::player::player_update_all> player_update_all{};
}  // namespace vs2::game::call

// line_up.cpp
namespace vs2::game::player {
void scene_line_up_players(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C1590, game::player::scene_line_up_players> scene_line_up_players{};
}  // namespace vs2::game::call

// mode_dispatch.cpp
namespace vs2::game::player {
void player_dispatch_by_mode(uint32_t selection, uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C102C08, game::player::player_dispatch_by_mode> player_dispatch_by_mode{};
}  // namespace vs2::game::call

// mode_options.cpp
namespace vs2::game::player {
uint32_t player_mode_allowed_bits(uint32_t bits, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C113202, game::player::player_mode_allowed_bits> player_mode_allowed_bits{};
}  // namespace vs2::game::call

// neighbour_requests.cpp
namespace vs2::game::player {
void ai_request_neighbour_actions(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B6B0A, game::player::ai_request_neighbour_actions> ai_request_neighbour_actions{};
}  // namespace vs2::game::call

// pair_check.cpp
namespace vs2::game::player {
void player_request_random_action(uint32_t owner, ContextPointer context);
int32_t player_pair_distance_check(uint32_t first, uint32_t second, ContextPointer context);
int32_t player_pair_with_opponent(uint32_t player, ContextPointer context);
int32_t player_check_no_blocking_holder(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B88F0, game::player::player_request_random_action> player_request_random_action{};
inline constexpr GameFunction<0x0C0B8CA6, game::player::player_pair_distance_check> player_pair_distance_check{};
inline constexpr GameFunction<0x0C0BAE9A, game::player::player_pair_with_opponent> player_pair_with_opponent{};
inline constexpr GameFunction<0x0C0C8014, game::player::player_check_no_blocking_holder> player_check_no_blocking_holder{};
}  // namespace vs2::game::call

// pair_choice.cpp
namespace vs2::game::player {
int32_t player_pick_pair_best(int32_t a, int32_t b, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E41D4, game::player::player_pick_pair_best> player_pick_pair_best{};
}  // namespace vs2::game::call

// pair_roles.cpp
namespace vs2::game::player {
void team_assign_pair_roles(uint32_t output, uint32_t side, ContextPointer context);
void team_assign_pair_roles_lane(uint32_t output, uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1030B0, game::player::team_assign_pair_roles> team_assign_pair_roles{};
inline constexpr GameFunction<0x0C10334A, game::player::team_assign_pair_roles_lane> team_assign_pair_roles_lane{};
}  // namespace vs2::game::call

// plain_appearance.cpp
namespace vs2::game::player {
void set_plain_appearance(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E03A0, game::player::set_plain_appearance> player_store_pose_pair_3488{};
}  // namespace vs2::game::call

// player_parts.cpp
namespace vs2::game::player {
void setup_player_parts(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DFB14, game::player::setup_player_parts> player_setup_parts{};
}  // namespace vs2::game::call

// ranking.cpp
namespace vs2::game::player {
void hud_draw_unit_row(uint32_t rightSide, uint32_t count, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8DA6, game::player::hud_draw_unit_row> hud_draw_unit_row{};
}  // namespace vs2::game::call

// refresh.cpp
namespace vs2::game::player {
void team_refresh_changes(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FF846, game::player::team_refresh_changes> team_refresh_changes{};
}  // namespace vs2::game::call

// request_steps.cpp
namespace vs2::game::player {
void request_action_bit_step(uint32_t /*unused*/, uint32_t player, float x, float z, ContextPointer context);
void request_table_action_step(uint32_t side, ContextPointer context);
void reset_state_step(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B5AA8, game::player::request_action_bit_step> player_request_action_bit_step{};
inline constexpr GameFunction<0x0C0B97AA, game::player::request_table_action_step> player_request_table_action_step{};
inline constexpr GameFunction<0x0C0B9DEA, game::player::reset_state_step> player_reset_state_step{};
}  // namespace vs2::game::call

// requests.cpp
namespace vs2::game::player {
void set_pending_action(uint32_t argument, uint32_t code, float x, float y, ContextPointer context);
void player_set_team_request(uint32_t player, uint32_t wordB, uint32_t wordA, float valueA, float valueB);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B96DC, game::player::set_pending_action> player_set_pending_action{};
inline constexpr GameFunction<0x0C0B9710, game::player::player_set_team_request> player_set_team_request{};
}  // namespace vs2::game::call

// role.cpp
namespace vs2::game::player {
void ai_update_pose(uint32_t ai, uint32_t modeArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E6B64, game::player::ai_update_pose> ai_update_pose{};
}  // namespace vs2::game::call

// role_tables.cpp
namespace vs2::game::player {
void team_build_role_tables(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FDEB8, game::player::team_build_role_tables> team_build_role_tables{};
}  // namespace vs2::game::call

// role_tail.cpp
namespace vs2::game::player {
void ai_update_role_pose_tail(uint32_t ai, uint32_t modeArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E6D94, game::player::ai_update_role_pose_tail> player_zone_pair_lookup{};
}  // namespace vs2::game::call

// row_positions.cpp
namespace vs2::game::player {
void team_choose_zone_players(uint32_t record, ContextPointer context);
void team_assign_row_positions(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F0CEE, game::player::team_choose_zone_players> team_choose_zone_players{};
inline constexpr GameFunction<0x0C0F1468, game::player::team_assign_row_positions> team_assign_row_positions{};
}  // namespace vs2::game::call

// scan_window.cpp
namespace vs2::game::player {
void player_clamp_scan_window(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4374, game::player::player_clamp_scan_window> player_clamp_scan_window{};
}  // namespace vs2::game::call

// selected_slot.cpp
namespace vs2::game::player {
void player_update_role_mask_counter(uint32_t record, ContextPointer context);
void player_set_active_slot(uint32_t record, int32_t slot, ContextPointer context);
void player_enqueue_event9(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E70FE, game::player::player_update_role_mask_counter> player_update_role_mask_counter{};
inline constexpr GameFunction<0x0C0FF79A, game::player::player_set_active_slot> player_set_active_slot{};
inline constexpr GameFunction<0x0C105C8E, game::player::player_enqueue_event9> player_enqueue_event9{};
}  // namespace vs2::game::call

// selection.cpp
namespace vs2::game::player {
uint32_t player_pick_preferred(uint32_t first, uint32_t second, ContextPointer context);
int32_t player_try_switch_state(uint32_t ai, int32_t index, ContextPointer context);
void player_queue_event6_if_changed(uint32_t teamIndex, ContextPointer context);
int32_t player_find_slot_by_probe(uint32_t player, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E40D4, game::player::player_pick_preferred> player_pick_preferred{};
inline constexpr GameFunction<0x0C0E4A44, game::player::player_try_switch_state> player_try_switch_state{};
inline constexpr GameFunction<0x0C1055E2, game::player::player_queue_event6_if_changed> player_queue_event6_if_changed{};
inline constexpr GameFunction<0x0C105BD6, game::player::player_find_slot_by_probe> player_find_slot_by_probe{};
}  // namespace vs2::game::call

// set_piece_taker.cpp
namespace vs2::game::player {
void choose_set_piece_taker(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F1790, game::player::choose_set_piece_taker> team_choose_set_piece_taker{};
}  // namespace vs2::game::call

// side_action_code.cpp
namespace vs2::game::player {
int32_t team_side_action_code(uint32_t side, ContextPointer context);
int32_t team_kicker_busy_check(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B6F9C, game::player::team_side_action_code> team_side_action_code{};
inline constexpr GameFunction<0x0C0BB00E, game::player::team_kicker_busy_check> team_kicker_busy_check{};
}  // namespace vs2::game::call

// side_lists.cpp
namespace vs2::game::player {
void ai_build_side_lists(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F48BC, game::player::ai_build_side_lists> ai_build_side_lists{};
}  // namespace vs2::game::call

// side_routines.cpp
namespace vs2::game::player {
void dispatch_side_routine_b(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B8C1A, game::player::dispatch_side_routine_b> team_dispatch_side_routine_latch_676c{};
}  // namespace vs2::game::call

// side_slot_marks.cpp
namespace vs2::game::player {
void mark_side_slots(uint32_t side, uint32_t modeArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F2418, game::player::mark_side_slots> player_mark_side_slots{};
}  // namespace vs2::game::call

// side_swap.cpp
namespace vs2::game::player {
void match_swap_side_records();
void team_swap_sides(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD5F8, game::player::match_swap_side_records> match_swap_side_records{};
inline constexpr GameFunction<0x0C1026E4, game::player::team_swap_sides> team_swap_sides{};
}  // namespace vs2::game::call

// slot_flags.cpp
namespace vs2::game::player {
int32_t slot_flag_bit0(uint32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ABB30, game::player::slot_flag_bit0> player_get_flag_bit0{};
}  // namespace vs2::game::call

// slot_helpers.cpp
namespace vs2::game::player {
void player_select_slot_team_0(uint32_t record, uint32_t slot, ContextPointer context);
void player_select_slot_team_1(uint32_t record, uint32_t slot, ContextPointer context);
int32_t player_check_slot_team(uint32_t record, uint32_t team, ContextPointer context);
void player_clear_state_flags(uint32_t record, ContextPointer context);
void player_pack_state_bytes(uint8_t& outA, uint8_t& outB, uint8_t& outC, ContextPointer context);
void player_read_state_bytes(uint32_t record, ContextPointer context);
void player_set_mode_from_code(uint32_t record, uint32_t code, ContextPointer context);
int32_t player_angle_within_limit(uint32_t record, uint32_t angle, int32_t matched);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EF26A, game::player::player_select_slot_team_0> player_select_slot_team_0{};
inline constexpr GameFunction<0x0C0EF2A0, game::player::player_select_slot_team_1> player_select_slot_team_1{};
inline constexpr GameFunction<0x0C0F5162, game::player::player_check_slot_team> player_check_slot_team{};
inline constexpr GameFunction<0x0C0F5824, game::player::player_clear_state_flags> player_clear_state_flags{};
inline constexpr GameFunction<0x0C0F947E, game::player::player_pack_state_bytes> player_pack_state_bytes{};
inline constexpr GameFunction<0x0C0F94FA, game::player::player_read_state_bytes> player_read_state_bytes{};
inline constexpr GameFunction<0x0C0F9590, game::player::player_set_mode_from_code> player_set_mode_from_code{};
inline constexpr GameFunction<0x0C102502, game::player::player_angle_within_limit> player_angle_within_limit{};
}  // namespace vs2::game::call

// slot_player_lookup.cpp
namespace vs2::game::player {
int32_t slot_player_index(uint32_t team, int8_t slot);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FE720, game::player::slot_player_index> team_slot_player_index{};
}  // namespace vs2::game::call

// slot_queries.cpp
namespace vs2::game::player {
void load_owner_status(uint32_t out, ContextPointer context);
int32_t ball_end_zone(ContextPointer context);
int32_t slot_role_byte(uint32_t index, ContextPointer context);
void pair_distance_to_record(uint32_t out, ContextPointer context);
void set_pair_index(uint32_t pair, uint32_t value, uint32_t index, uint32_t argument, ContextPointer context);
void set_slot_state_word(uint32_t record, int32_t value, ContextPointer /*context*/);
int32_t state_two_flag(int32_t value, ContextPointer context);
void update_airborne_flags(uint32_t record);
int32_t threshold_tier(uint32_t holder, float value, ContextPointer context);
void reset_slot_timer(uint32_t record);
uint32_t slot_flag_bit8(uint32_t index, ContextPointer context);
uint32_t slot_flag_bit6(uint32_t index, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07EFD4, game::player::load_owner_status> ai_load_owner_status{};
inline constexpr GameFunction<0x0C094F0A, game::player::ball_end_zone> ball_end_zone_code{};
inline constexpr GameFunction<0x0C0952CC, game::player::slot_role_byte> player_slot_role_byte{};
inline constexpr GameFunction<0x0C096240, game::player::pair_distance_to_record> ai_pair_distance_to_record{};
inline constexpr GameFunction<0x0C096A16, game::player::set_pair_index> ai_set_pair_index{};
inline constexpr GameFunction<0x0C09C6DE, game::player::set_slot_state_word> player_set_slot_state_word{};
inline constexpr GameFunction<0x0C09C7A0, game::player::state_two_flag> player_state_two_flag{};
inline constexpr GameFunction<0x0C09CEC8, game::player::update_airborne_flags> player_update_airborne_flags{};
inline constexpr GameFunction<0x0C0A236E, game::player::threshold_tier> ai_threshold_tier{};
inline constexpr GameFunction<0x0C0AA7BC, game::player::reset_slot_timer> player_reset_slot_timer{};
inline constexpr GameFunction<0x0C0ABB5C, game::player::slot_flag_bit8> player_get_flag_bit8{};
inline constexpr GameFunction<0x0C0ABB74, game::player::slot_flag_bit6> player_get_flag_bit6{};
}  // namespace vs2::game::call

// slot_reassign.cpp
namespace vs2::game::player {
// Up to five player numbers; a function that takes one says how many it uses.
struct PlayerNumbers {
    int32_t number[5] = {};
};
void reassign_blocked_slots(uint32_t /*unused*/, int32_t side, int32_t count, PlayerNumbers& slots, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F54A6, game::player::reassign_blocked_slots> team_reassign_blocked_slots{};
}  // namespace vs2::game::call

// slot_table.cpp
namespace vs2::game::player {
void player_refresh_slot_table(uint32_t record, int32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E7654, game::player::player_refresh_slot_table> player_refresh_slot_table{};
}  // namespace vs2::game::call

// slot_targets.cpp
namespace vs2::game::player {
int32_t choose_slot_target(uint32_t out, uint32_t slotIndex, int32_t code, ContextPointer context);
void update_group_flags(uint32_t request, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C096AA2, game::player::choose_slot_target> ai_choose_slot_target{};
inline constexpr GameFunction<0x0C096D30, game::player::update_group_flags> ai_update_group_flags{};
}  // namespace vs2::game::call

// speed_rows.cpp
namespace vs2::game::player {
void select_speed_rows(uint32_t team, uint32_t changed, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FEA78, game::player::select_speed_rows> match_select_speed_rows{};
}  // namespace vs2::game::call

// support_chain.cpp
namespace vs2::game::player {
void team_build_support_chain(uint32_t pair, uint32_t teamIndex, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C104508, game::player::team_build_support_chain> team_build_support_chain{};
}  // namespace vs2::game::call

// support_players.cpp
namespace vs2::game::player {
void team_choose_support_players(uint32_t selection, uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C105CBC, game::player::team_choose_support_players> team_choose_support_players{};
}  // namespace vs2::game::call

// support_points.cpp
namespace vs2::game::player {
void team_entry_update_target_point(uint32_t points, uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1061A8, game::player::team_entry_update_target_point> team_entry_update_target_point{};
}  // namespace vs2::game::call

// target_slot_search.cpp
namespace vs2::game::player {
int32_t player_search_target_slot(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1010F0, game::player::player_search_target_slot> player_search_target_slot{};
}  // namespace vs2::game::call

// target_window.cpp
namespace vs2::game::player {
int32_t team_target_window(uint32_t /*unused*/, uint32_t teamIndex, float& outX0, float& outZ0, float fromX,
                           float fromZ, float& outX1, float& outZ1, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C103EA4, game::player::team_target_window> team_target_window{};
}  // namespace vs2::game::call

// timer.cpp
namespace vs2::game::player {
void player_tick_timer_600(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1000B2, game::player::player_tick_timer_600> player_tick_timer_600{};
}  // namespace vs2::game::call

// wide_mate.cpp
namespace vs2::game::player {
int32_t player_wide_mate_option(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B4124, game::player::player_wide_mate_option> player_wide_mate_option{};
}  // namespace vs2::game::call

// window_runners.cpp
namespace vs2::game::player {
int32_t team_send_window_runners(uint32_t unused, uint32_t teamIndex, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C103704, game::player::team_send_window_runners> team_send_window_runners{};
}  // namespace vs2::game::call
