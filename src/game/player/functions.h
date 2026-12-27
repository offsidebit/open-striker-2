// Functions of src/game/player that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "player/action_word.h"
#include "camera/camera_record.h"

// action_codes.cpp
namespace vs2::game::player {
bool byte_0x2fe_at_least_71(uint32_t record);
int32_t action_code_from_angle(uint32_t teamIndex, int32_t angle, ContextPointer context);
uint32_t action_class(uint32_t code);
bool action_is_passive(uint32_t code);
void set_action_request(uint32_t ball, uint32_t code, uint32_t param, uint32_t extra);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09CB84, game::player::byte_0x2fe_at_least_71> player_target_action_code_ge_71{};
inline constexpr GameFunction<0x0C0B1DF8, game::player::action_code_from_angle> player_action_code_from_angle{};
inline constexpr GameFunction<0x0C0B4344, game::player::action_class> player_action_class{};
inline constexpr GameFunction<0x0C0B46E4, game::player::action_is_passive> player_action_is_passive{};
inline constexpr GameFunction<0x0C0B5A5A, game::player::set_action_request> ball_set_action_request{};
}  // namespace vs2::game::call

// angle_checks.cpp
namespace vs2::game::player {
uint32_t angle16_biased(uint32_t record);
bool turning_fast(uint32_t record);
void player_angle_abs_diff(uint32_t record, ContextPointer context);
void player_action_range_check(uint32_t record, ContextPointer context);
int32_t player_clamp_angle_idx(uint32_t record);
int32_t player_angle_near_class(uint32_t record, uint32_t angle, int32_t matched);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E4EEC, game::player::angle16_biased> player_get_angle16_biased{};
inline constexpr GameFunction<0x0C0E50C4, game::player::turning_fast> player_is_turning_fast{};
inline constexpr GameFunction<0x0C0F0FF4, game::player::player_angle_abs_diff> player_angle_abs_diff{};
inline constexpr GameFunction<0x0C0F1404, game::player::player_action_range_check> player_action_range_check{};
inline constexpr GameFunction<0x0C0F23BA, game::player::player_clamp_angle_idx> player_clamp_angle_idx{};
inline constexpr GameFunction<0x0C1024AC, game::player::player_angle_near_class> player_angle_near_class{};
}  // namespace vs2::game::call

// anim_key_lookup.cpp
namespace vs2::game::player {
uint32_t player_anim_find_key(uint32_t passthrough, uint32_t player, uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED7B2, game::player::player_anim_find_key> player_anim_find_key_for_contact{};
}  // namespace vs2::game::call

// anim_state_dispatch.cpp
namespace vs2::game::player {
void anim_state_dispatch(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05D2BC, game::player::anim_state_dispatch> player_anim_state_dispatch{};
}  // namespace vs2::game::call

// anim_step_offsets.cpp
namespace vs2::game::player {
void anim_step_helper(uint32_t holder, float& first, float& second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CA338, game::player::anim_step_helper> player_anim_step_helper{};
}  // namespace vs2::game::call

// cell_lookups.cpp
namespace vs2::game::player {
int32_t player_zone_value_rel(uint32_t record, uint32_t coordinate);
void player_zone_pair_rel(uint32_t record, uint32_t coordinate, uint8_t& outA, uint32_t& outB);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E6E88, game::player::player_zone_value_rel> player_zone_value_rel{};
inline constexpr GameFunction<0x0C0E6E9E, game::player::player_zone_pair_rel> player_zone_pair_rel{};
}  // namespace vs2::game::call

// context_checks.cpp
namespace vs2::game::player {
int32_t team_mark_sign(uint32_t player, ContextPointer context);
int32_t pair_kinds_match(uint32_t pair, ContextPointer context);
int32_t player_type_is_special(uint32_t ai);
int32_t player_check_idle_flag(uint32_t ai, ContextPointer context);
void player_eligible_check(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B0A4C, game::player::team_mark_sign> player_team_mark_sign{};
inline constexpr GameFunction<0x0C0BB7F8, game::player::pair_kinds_match> player_pair_kinds_match{};
inline constexpr GameFunction<0x0C0E132A, game::player::player_type_is_special> player_type_is_special{};
inline constexpr GameFunction<0x0C0E4B4E, game::player::player_check_idle_flag> player_check_idle_flag{};
inline constexpr GameFunction<0x0C0FDBD2, game::player::player_eligible_check> player_eligible_check{};
}  // namespace vs2::game::call

// controller_handovers.cpp
namespace vs2::game::player {
void controller_stat_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09CAE4, game::player::controller_stat_step> player_state_record_init_team_stat{};
}  // namespace vs2::game::call

// current_target.cpp
namespace vs2::game::player {
int32_t keep_current_target(ContextPointer context);
void player_set_target_if_free(uint32_t ai, uint32_t candidate);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C8084, game::player::keep_current_target> player_keep_current_target{};
inline constexpr GameFunction<0x0C0E4C18, game::player::player_set_target_if_free> player_set_target_if_free{};
}  // namespace vs2::game::call

// field_steps.cpp
namespace vs2::game::player {
void lookup_map_cell_value(uint32_t a, uint32_t b, ActionChoice& out);
void entity_reach_values(uint32_t out, uint32_t player, ContextPointer context);
void count_down_timers(uint32_t record);
void reset_list_cursors();
void copy_pass_fields(uint32_t from, uint32_t to);
void shift_slots_888_to_900(uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062430, game::player::lookup_map_cell_value> player_lookup_map_cell_value{};
inline constexpr GameFunction<0x0C0692C0, game::player::entity_reach_values> player_flag_test_table{};
inline constexpr GameFunction<0x0C0BD572, game::player::count_down_timers> player_countdown_timers_12_and_2_fields{};
inline constexpr GameFunction<0x0C0E0620, game::player::reset_list_cursors> player_reset_list_cursors{};
inline constexpr GameFunction<0x0C0E70CE, game::player::copy_pass_fields> player_copy_pass_fields_if_free{};
inline constexpr GameFunction<0x0C102544, game::player::shift_slots_888_to_900> player_clear_bytes_888_900{};
}  // namespace vs2::game::call

// frame_update.cpp
namespace vs2::game::player {
void frame_update(uint32_t record, uint32_t owner);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0696AC, game::player::frame_update> player_frame_update{};
}  // namespace vs2::game::call

// gate.cpp
namespace vs2::game::player {
int32_t player_mode_gate_check(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E825A, game::player::player_mode_gate_check> player_mode_gate_check{};
}  // namespace vs2::game::call

// geometry.cpp
namespace vs2::game::player {
void player_calc_speed_scale(uint32_t record, ContextPointer context);
int32_t ball_dist_from_point(uint32_t point, ContextPointer context);
int32_t player_copy_vel_from_track(uint32_t record, uint32_t slot, uint32_t entry, ContextPointer context);
void player_check_kick_id_table(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F0760, game::player::player_calc_speed_scale> player_calc_speed_scale{};
inline constexpr GameFunction<0x0C0F1B50, game::player::ball_dist_from_point> ball_dist_from_point{};
inline constexpr GameFunction<0x0C0F43B6, game::player::player_copy_vel_from_track> player_copy_vel_from_track{};
inline constexpr GameFunction<0x0C0F76DA, game::player::player_check_kick_id_table> player_check_kick_id_table{};
}  // namespace vs2::game::call

// lane_entries.cpp
namespace vs2::game::player {
void init_lane_entry(uint32_t entry, uint32_t index, ContextPointer context);
void init_lane_entries();
void init_lane_entries_alias();
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08EA24, game::player::init_lane_entry> player_init_lane_entry{};
inline constexpr GameFunction<0x0C08EA96, game::player::init_lane_entries> player_init_lane_entries{};
inline constexpr GameFunction<0x0C08EADC, game::player::init_lane_entries_alias> player_init_lane_entries_alias{};
}  // namespace vs2::game::call

// line_depth.cpp
namespace vs2::game::player {
void ai_record_set_depth(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F58BA, game::player::ai_record_set_depth> ai_record_set_depth{};
}  // namespace vs2::game::call

// list_helpers.cpp
namespace vs2::game::player {
void rank_descending(const int32_t* values, int32_t* ranks, int32_t count);
void rank_words_descending(uint32_t values, uint32_t ranks, uint32_t count);
int32_t clear_listed_flags(ContextPointer context);
void player_event_queue_clear();
void player_event_queue2_clear();
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C084988, game::player::rank_words_descending> rank_words_descending{};
inline constexpr GameFunction<0x0C085A70, game::player::clear_listed_flags> player_clear_listed_flags{};
inline constexpr GameFunction<0x0C102962, game::player::player_event_queue_clear> player_event_queue_clear{};
inline constexpr GameFunction<0x0C104CB8, game::player::player_event_queue2_clear> player_event_queue2_clear{};
}  // namespace vs2::game::call

// masks.cpp
namespace vs2::game::player {
int32_t classify_pose_flags(uint32_t slot, uint32_t& out, ContextPointer context);
void update_pose_limit(uint32_t record, ContextPointer context);
void step_pose_state(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E16C0, game::player::classify_pose_flags> player_classify_pose_flags{};
inline constexpr GameFunction<0x0C0E68FE, game::player::update_pose_limit> player_update_pose_limit{};
inline constexpr GameFunction<0x0C0E6EB4, game::player::step_pose_state> player_step_pose_state{};
}  // namespace vs2::game::call

// motion_turn_reset.cpp
namespace vs2::game::player {
void reset_motion_turn_small(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078378, game::player::reset_motion_turn_small> player_reset_motion_turn_small{};
}  // namespace vs2::game::call

// pad_level.cpp
namespace vs2::game::player {
void player_step_pad_level(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4154, game::player::player_step_pad_level> player_step_pad_level{};
}  // namespace vs2::game::call

// pitch_regions.cpp
namespace vs2::game::player {
bool in_side_rectangle(float x, float z);
bool in_corner_zone(float x, float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A206C, game::player::in_side_rectangle> player_in_side_rectangle{};
inline constexpr GameFunction<0x0C0A487A, game::player::in_corner_zone> player_in_corner_zone{};
}  // namespace vs2::game::call

// placement.cpp
namespace vs2::game::player {
void place_player(uint32_t first, uint32_t entity, uint32_t anim, uint32_t flags, float animFrame, float rate);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06B488, game::player::place_player> player_place_from_entity{};
}  // namespace vs2::game::call

// player_separation.cpp
namespace vs2::game::player {
void push_apart_part_midpoints(uint32_t pairs, ContextPointer context);
void separate_players(uint32_t pairs, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07B3CC, game::player::push_apart_part_midpoints> ai_pair_push_apart_midpoints{};
inline constexpr GameFunction<0x0C07B88C, game::player::separate_players> player_separate_overlapping{};
}  // namespace vs2::game::call

// player_table.cpp
namespace vs2::game::player {
void init_ai_slots_thunk();
void reset_all_players();
void init_player_table();
void set_all_players_state(ContextPointer context);
void set_match_slot(uint32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F016, game::player::init_ai_slots_thunk> ai_init_slots_thunk{};
inline constexpr GameFunction<0x0C091C3E, game::player::reset_all_players> player_reset_all{};
inline constexpr GameFunction<0x0C0926A4, game::player::init_player_table> player_init_table{};
inline constexpr GameFunction<0x0C0926FE, game::player::set_all_players_state> match_set_all_players_state{};
inline constexpr GameFunction<0x0C09A972, game::player::set_match_slot> match_select_slot{};
}  // namespace vs2::game::call

// pose_record_init.cpp
namespace vs2::game::player {
uint32_t pose_record_init(uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA3DC, game::player::pose_record_init> player_pose_record_init{};
}  // namespace vs2::game::call

// position.cpp
namespace vs2::game::player {
void set_position(camera::CameraRecord& cam,float x,float y,float z,ContextPointer context);
void player_store_pos_xy(uint32_t record, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079B6A, game::player::set_position> player_set_position{};
inline constexpr GameFunction<0x0C0F25F8, game::player::player_store_pos_xy> player_store_pos_xy{};
}  // namespace vs2::game::call

// record_fields.cpp
namespace vs2::game::player {
uint32_t clamped_value(uint32_t record);
void pose_diff(uint32_t record);
void update_flag_0x5e(uint32_t record);
void set_value_0x4a4_clear_flag_0x100(uint32_t record, float value);
void set_pair_0x494(uint32_t record, float first, float second);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A878C, game::player::clamped_value> player_clamped_fixed_value{};
inline constexpr GameFunction<0x0C0AA4F4, game::player::pose_diff> player_pose_diff{};
inline constexpr GameFunction<0x0C0AA7EA, game::player::update_flag_0x5e> player_update_slot_flag_5e{};
inline constexpr GameFunction<0x0C0DAE38, game::player::set_value_0x4a4_clear_flag_0x100> player_set_value_4a4_clear_flag_100{};
inline constexpr GameFunction<0x0C0DAE46, game::player::set_pair_0x494> player_set_pair_0x494{};
}  // namespace vs2::game::call

// record_reset.cpp
namespace vs2::game::player {
void player_bind_slot_record(uint32_t record, uint32_t side, uint32_t index, ContextPointer context);
void player_reset_state(uint32_t record);
void player_reset_full(uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E52E4, game::player::player_bind_slot_record> player_bind_slot_record{};
inline constexpr GameFunction<0x0C0E5374, game::player::player_reset_state> player_reset_state{};
inline constexpr GameFunction<0x0C0E537E, game::player::player_reset_full> player_reset_full{};
}  // namespace vs2::game::call

// record_resets.cpp
namespace vs2::game::player {
void reset_group_record(uint32_t record);
void reset_option_record(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07F8EC, game::player::reset_group_record> ai_reset_group_record{};
inline constexpr GameFunction<0x0C084ACC, game::player::reset_option_record> ai_reset_option_record{};
}  // namespace vs2::game::call

// records.cpp
namespace vs2::game::player {
void set_flags_pair(camera::CameraRecord& cam,uint32_t byteValue,uint32_t halfValue);
void reset_turn_state(camera::CameraRecord& cam);
void get_pos_out(camera::CameraRecord& cam,float& outX,float& outY,float& outZ);
void init_record(uint32_t record);
void init_handle(uint32_t record, uint32_t id);
void advance_step_cursor(uint32_t record);
void advance_wrapping_counter(uint32_t record);
void clear_ai_slot(uint32_t slot);
void reset_slot(uint32_t slot);
void player_store_pair(uint32_t out, uint32_t first, uint32_t second);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078BA8, game::player::set_flags_pair> player_set_flags_pair{};
inline constexpr GameFunction<0x0C0793BC, game::player::reset_turn_state> player_reset_turn_state{};
inline constexpr GameFunction<0x0C07A406, game::player::get_pos_out> player_get_pos_out{};
inline constexpr GameFunction<0x0C07C5D0, game::player::init_record> player_init_step_record{};
inline constexpr GameFunction<0x0C07EFB0, game::player::init_handle> player_init_step_handle{};
inline constexpr GameFunction<0x0C07F36C, game::player::advance_step_cursor> ai_advance_step_cursor{};
inline constexpr GameFunction<0x0C08AE42, game::player::advance_wrapping_counter> player_advance_wrapping_counter{};
inline constexpr GameFunction<0x0C08F002, game::player::clear_ai_slot> ai_clear_slot{};
inline constexpr GameFunction<0x0C091C5C, game::player::reset_slot> player_reset_slot{};
inline constexpr GameFunction<0x0C10413A, game::player::player_store_pair> player_store_pair{};
}  // namespace vs2::game::call

// refresh.cpp
namespace vs2::game::player {
int32_t reset_slot_request(uint32_t slot, ContextPointer context);
int32_t slot_in_match_mode(uint32_t player, ContextPointer context);
void player_refresh_slot_frame_update_pair(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CD2C0, game::player::reset_slot_request> player_reset_slot_request{};
inline constexpr GameFunction<0x0C0E111C, game::player::slot_in_match_mode> player_slot_in_match_mode{};
inline constexpr GameFunction<0x0C0E688E, game::player::player_refresh_slot_frame_update_pair> player_refresh_slot_frame_update_pair{};
}  // namespace vs2::game::call

// replay_slot_init.cpp
namespace vs2::game::player {
void player_init_goal_replay_slot(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D2AB8, game::player::player_init_goal_replay_slot> player_init_goal_replay_slot{};
}  // namespace vs2::game::call

// resets.cpp
namespace vs2::game::player {
void reset_motion(camera::CameraRecord& cam);
bool state_is_special(uint32_t record);
bool flags_bit10_without_bit11(uint32_t record);
void clear_pass_state(uint32_t player);
void clear_flags_0x2d0(uint32_t player);
void reset_state_600(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C076EDC, game::player::reset_motion> player_reset_motion{};
inline constexpr GameFunction<0x0C0E4C42, game::player::state_is_special> player_owner_action_is_special{};
inline constexpr GameFunction<0x0C0E4C66, game::player::flags_bit10_without_bit11> player_test_flags_0x18{};
inline constexpr GameFunction<0x0C0E75AC, game::player::clear_pass_state> player_clear_pass_state{};
inline constexpr GameFunction<0x0C0FFB1E, game::player::clear_flags_0x2d0> player_clear_flags_0x2d0{};
inline constexpr GameFunction<0x0C0FFF7C, game::player::reset_state_600> player_reset_state_600{};
}  // namespace vs2::game::call

// role_marker.cpp
namespace vs2::game::player {
void draw_role_marker(uint32_t player, uint32_t model, uint32_t index, float offsetX, float /*unused*/, float offsetZ,
                      float growth);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DC740, game::player::draw_role_marker> player_draw_role_marker{};
}  // namespace vs2::game::call

// side_rating.cpp
namespace vs2::game::player {
int32_t update_side_rating(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ACE88, game::player::update_side_rating> player_update_side_rating{};
}  // namespace vs2::game::call

// side_rating_scores.cpp
namespace vs2::game::player {
int32_t side_rating_score_8(ContextPointer context);
int32_t side_rating_score_5(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AD088, game::player::side_rating_score_8> player_side_rating_score_side0{};
inline constexpr GameFunction<0x0C0AD160, game::player::side_rating_score_5> player_side_rating_score_side1{};
}  // namespace vs2::game::call

// slot_checks.cpp
namespace vs2::game::player {
int32_t check_action_row_masks(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E77AC, game::player::check_action_row_masks> player_check_action_row_masks{};
}  // namespace vs2::game::call

// sound_level.cpp
namespace vs2::game::player {
void send_sound_level(uint32_t record, int32_t offset);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C095178, game::player::send_sound_level> snd_send_level{};
}  // namespace vs2::game::call

// state.cpp
namespace vs2::game::player {
void clear_flag_0x85(uint32_t player);
void reset_motion_state(uint32_t player, uint32_t other);
int32_t compare_x_side(uint32_t player, uint32_t match);
int32_t side_class(uint32_t player, uint32_t other);
void clear_state_block(uint32_t block);
void vec3_set_at_0x1c(uint32_t record, float x, float y, float z);
void vec3_copy_to_0x1c(uint32_t record, uint32_t source);
void init_scaled_pair(uint32_t pair, uint32_t first);
void init_scaled_pair_record(uint32_t record, uint32_t first, uint32_t second, uint32_t tag, uint32_t pairAFirst,
                             uint32_t pairBFirst);
int32_t index_from_id(int32_t id);
bool special_id_in_range(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062890, game::player::clear_flag_0x85> player_clear_flag_0x85{};
inline constexpr GameFunction<0x0C063688, game::player::reset_motion_state> player_reset_motion_state{};
inline constexpr GameFunction<0x0C064578, game::player::compare_x_side> ai_compare_x_side{};
inline constexpr GameFunction<0x0C0655A4, game::player::side_class> player_side_class{};
inline constexpr GameFunction<0x0C0657DC, game::player::clear_state_block> player_clear_state_block{};
inline constexpr GameFunction<0x0C065812, game::player::vec3_set_at_0x1c> vec3_set_at_0x1c{};
inline constexpr GameFunction<0x0C065820, game::player::vec3_copy_to_0x1c> vec3_copy_to_0x1c{};
inline constexpr GameFunction<0x0C065838, game::player::init_scaled_pair> player_init_scaled_pair{};
inline constexpr GameFunction<0x0C06584E, game::player::init_scaled_pair_record> player_init_scaled_pair_record{};
inline constexpr GameFunction<0x0C0685E4, game::player::index_from_id> player_index_from_id{};
inline constexpr GameFunction<0x0C068FB0, game::player::special_id_in_range> player_special_id_in_range{};
}  // namespace vs2::game::call

// state_change.cpp
namespace vs2::game::player {
void record_state_change(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06A724, game::player::record_state_change> player_record_state_change{};
}  // namespace vs2::game::call

// state_default.cpp
namespace vs2::game::player {
void player_reset_to_default(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06B038, game::player::player_reset_to_default> player_reset_to_default{};
}  // namespace vs2::game::call

// state_entry.cpp
namespace vs2::game::player {
void cell_difference(uint32_t a, uint32_t b, ActionChoice& out);
float entry_time(uint32_t first, uint32_t second);
void clear_player_flags(ContextPointer context);
void set_state(camera::CameraRecord& cam,uint32_t state);
void clear_flags(camera::CameraRecord& cam);
void enter_state_3_or_4(camera::CameraRecord& cam,ContextPointer context);
void enter_state_5(camera::CameraRecord& cam,ContextPointer context);
void enter_state_6(camera::CameraRecord& cam);
void enter_state_7(camera::CameraRecord& cam,ContextPointer context);
void enter_state_8(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062478, game::player::cell_difference> ai_cell_value_for_difference{};
inline constexpr GameFunction<0x0C068698, game::player::entry_time> ai_entry_time_float{};
inline constexpr GameFunction<0x0C06F712, game::player::clear_player_flags> ai_clear_player_flags{};
inline constexpr GameFunction<0x0C076ED4, game::player::set_state> player_set_state{};
inline constexpr GameFunction<0x0C076FE4, game::player::clear_flags> player_clear_flags{};
inline constexpr GameFunction<0x0C077FDA, game::player::enter_state_3_or_4> player_enter_state_3_or_4{};
inline constexpr GameFunction<0x0C07808C, game::player::enter_state_5> player_enter_state_5{};
inline constexpr GameFunction<0x0C0780D2, game::player::enter_state_6> player_enter_state_6{};
inline constexpr GameFunction<0x0C0781F6, game::player::enter_state_7> player_enter_state_7{};
inline constexpr GameFunction<0x0C0782F2, game::player::enter_state_8> player_enter_state_8{};
}  // namespace vs2::game::call

// state_entry_reset.cpp
namespace vs2::game::player {
void reset_on_state_entry(uint32_t record, uint32_t player, uint32_t entry);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070378, game::player::reset_on_state_entry> ai_reset_on_state_entry{};
}  // namespace vs2::game::call

// state_follow.cpp
namespace vs2::game::player {
void follow_target_step(camera::CameraRecord& cam,float limit);
void follow_state_step(camera::CameraRecord& cam,float value,uint32_t holdTime,uint32_t byte95,uint32_t byte102,
    ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0789A0, game::player::follow_target_step> player_follow_target_step{};
inline constexpr GameFunction<0x0C0789CC, game::player::follow_state_step> player_follow_state_step{};
}  // namespace vs2::game::call

// state_gate.cpp
namespace vs2::game::player {
int32_t enter_state(uint32_t player, uint32_t other, uint32_t value, uint32_t code, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07030E, game::player::enter_state> player_enter_state{};
}  // namespace vs2::game::call

// state_init.cpp
namespace vs2::game::player {
void clear_player_state(uint32_t record);
void init_player_state(uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09C840, game::player::clear_player_state> player_clear_state_record{};
inline constexpr GameFunction<0x0C09CB68, game::player::init_player_state> player_init_state_record{};
}  // namespace vs2::game::call

// state_latches.cpp
namespace vs2::game::player {
float player_anim_rate_factor(uint32_t player,camera::CameraRecord& cam,ContextPointer context);
void player_latch_prev_state(uint32_t player, ContextPointer context);
void player_anim_pick_state(uint32_t player, uint32_t match);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BAB74, game::player::player_anim_rate_factor> player_anim_rate_factor{};
inline constexpr GameFunction<0x0C0E8414, game::player::player_latch_prev_state> player_latch_prev_state{};
inline constexpr GameFunction<0x0C0EF030, game::player::player_anim_pick_state> player_anim_pick_state{};
}  // namespace vs2::game::call

// state_reset.cpp
namespace vs2::game::player {
void player_init_action_state(uint32_t state);
void player_reset_action_slot_state(uint32_t state, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F5714, game::player::player_init_action_state> player_init_action_state{};
inline constexpr GameFunction<0x0C0F5790, game::player::player_reset_action_slot_state> player_reset_action_slot_state{};
}  // namespace vs2::game::call

// sync.cpp
namespace vs2::game::player {
void player_sync_pos_slot(uint32_t record, ContextPointer context);
void player_sync_flags(uint32_t record, ContextPointer context);
void player_sync_from_input(uint32_t record, ContextPointer context);
void player_sync_pos_vec(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F522A, game::player::player_sync_pos_slot> player_sync_pos_slot{};
inline constexpr GameFunction<0x0C0F5276, game::player::player_sync_flags> player_sync_flags{};
inline constexpr GameFunction<0x0C0F538A, game::player::player_sync_from_input> player_sync_from_input{};
inline constexpr GameFunction<0x0C0F5422, game::player::player_sync_pos_vec> player_sync_pos_vec{};
}  // namespace vs2::game::call

// tables.cpp
namespace vs2::game::player {
float table_byte_as_float(uint32_t kind, uint32_t row, uint32_t column);
void copy_pose_animation(uint32_t player, ContextPointer context);
void start_state_clip(uint32_t player, ContextPointer context);
void set_speed_by_distance(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C96EA, game::player::table_byte_as_float> player_table_byte_as_float{};
inline constexpr GameFunction<0x0C0E0106, game::player::copy_pose_animation> player_copy_pose_animation{};
inline constexpr GameFunction<0x0C0E0234, game::player::start_state_clip> player_start_state_clip{};
inline constexpr GameFunction<0x0C0F742C, game::player::set_speed_by_distance> player_set_speed_by_distance{};
}  // namespace vs2::game::call

// team_neighbours.cpp
namespace vs2::game::player {
uint32_t collect_team_neighbours(int8_t count, int8_t side, int8_t skip, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E1816, game::player::collect_team_neighbours> player_collect_team_neighbours{};
}  // namespace vs2::game::call

// timer_state.cpp
namespace vs2::game::player {
void player_update_timer_state(uint32_t state, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F755C, game::player::player_update_timer_state> player_update_timer_state{};
}  // namespace vs2::game::call

// tracking.cpp
namespace vs2::game::player {
void player_update_move_delta(uint32_t player, ContextPointer context);
void player_update_facing_latch(uint32_t player, ContextPointer context);
void player_anim_advance_keys(uint32_t player, uint32_t& cursor, int32_t count);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E6494, game::player::player_update_move_delta> player_update_move_delta{};
inline constexpr GameFunction<0x0C0E65C4, game::player::player_update_facing_latch> player_update_facing_latch{};
inline constexpr GameFunction<0x0C0EF0CE, game::player::player_anim_advance_keys> player_anim_advance_keys{};
}  // namespace vs2::game::call

// update_movement.cpp
namespace vs2::game::player {
void update_movement(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079F2C, game::player::update_movement> player_update_movement{};
}  // namespace vs2::game::call

// angle_action_code.cpp
namespace vs2::game::player {
int32_t pick_action_code_by_angle(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C064B90, game::player::pick_action_code_by_angle> ai_pick_action_code_by_angle{};
}  // namespace vs2::game::call

// state_entry.cpp
namespace vs2::game::player {
int32_t pick_action_code(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C064FE6, game::player::pick_action_code> ai_pick_action_code{};
}  // namespace vs2::game::call

// target_heading.cpp
namespace vs2::game::player {
int32_t motion_target_heading(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078EB4, game::player::motion_target_heading> motion_target_heading{};
}  // namespace vs2::game::call

// turn_rate.cpp
namespace vs2::game::player {
int32_t apply_turn_rate(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078E6C, game::player::apply_turn_rate> player_apply_turn_rate{};
}  // namespace vs2::game::call
