// Functions of src/game/player/motion that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"

// act_point.cpp
namespace vs2::game::player {
int32_t player_act_walk_to_ai_point(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DBC1E, game::player::player_act_walk_to_ai_point> player_act_walk_to_ai_point{};
}  // namespace vs2::game::call

// action.cpp
namespace vs2::game::player {
void player_action_record_event(uint32_t record, uint32_t player, int32_t code);
void player_action_event_offset(uint32_t record, int32_t code, float& outX, float& outZ, ContextPointer context);
float player_speed_factor(uint32_t player);
int32_t player_angle_inside_arc(uint32_t record, uint32_t angle, float side, float degrees);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F2990, game::player::player_action_record_event> player_action_record_event{};
inline constexpr GameFunction<0x0C0F2A02, game::player::player_action_event_offset> player_action_event_offset{};
inline constexpr GameFunction<0x0C0F9166, game::player::player_speed_factor> player_speed_factor{};
inline constexpr GameFunction<0x0C102404, game::player::player_angle_inside_arc> player_angle_inside_arc{};
}  // namespace vs2::game::call

// action_attempts.cpp
namespace vs2::game::player {
int32_t perform_requested_action(uint32_t player, uint32_t other, ContextPointer context);
int32_t attempt_support_actions(uint32_t player, uint32_t other, ContextPointer context);
int32_t attempt_pass_action(uint32_t player, uint32_t other);
int32_t attempt_phase_action(uint32_t player, uint32_t other, uint32_t mode);
int32_t attempt_code4_action(uint32_t player, uint32_t other);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05E3D0, game::player::perform_requested_action> ai_perform_requested_action{};
inline constexpr GameFunction<0x0C05FBF8, game::player::attempt_support_actions> ai_attempt_support_actions{};
inline constexpr GameFunction<0x0C060830, game::player::attempt_pass_action> ai_attempt_pass_action{};
inline constexpr GameFunction<0x0C06342A, game::player::attempt_phase_action> ai_attempt_phase6_action{};
inline constexpr GameFunction<0x0C063DEC, game::player::attempt_code4_action> ai_attempt_code4_action{};
}  // namespace vs2::game::call

// action_begin.cpp
namespace vs2::game::player {
void reset_and_pair_all(uint32_t player, ContextPointer context);
void place_player_for_action(uint32_t action, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EF2C2, game::player::reset_and_pair_all> player_reset_and_pair_all{};
inline constexpr GameFunction<0x0C0EF95C, game::player::place_player_for_action> player_place_for_action{};
}  // namespace vs2::game::call

// action_latch.cpp
namespace vs2::game::player {
void update_action_latch(uint32_t state, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E77E4, game::player::update_action_latch> player_update_action_latch{};
}  // namespace vs2::game::call

// action_projection.cpp
namespace vs2::game::player {
int32_t project_action_points(uint32_t ai, uint32_t target, uint32_t level, PointXZ& actingOut, PointXZ& targetOut,
                              ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E2988, game::player::project_action_points> ai_project_action_points{};
}  // namespace vs2::game::call

// action_select.cpp
namespace vs2::game::player {
int32_t player_default_action(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EE1E4, game::player::player_default_action> player_default_action{};
}  // namespace vs2::game::call

// action_start_points.cpp
namespace vs2::game::player {
void set_action_start_points(uint32_t actionPlayer, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EF36A, game::player::set_action_start_points> player_set_action_start_points{};
}  // namespace vs2::game::call

// action_weight.cpp
namespace vs2::game::player {
float ai_action_weight(uint32_t record, uint32_t action, float previous, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E25F4, game::player::ai_action_weight> ai_action_weight{};
}  // namespace vs2::game::call

// anim.cpp
namespace vs2::game::player {
uint32_t player_anim_key_for_action(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EE6B2, game::player::player_anim_key_for_action> player_anim_key_for_action{};
}  // namespace vs2::game::call

// anim_set.cpp
namespace vs2::game::player {
int32_t start_animation(uint32_t record, int32_t anim, uint32_t flags, float frame, float rate, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA4E0, game::player::start_animation> player_anim_set{};
}  // namespace vs2::game::call

// anim_state.cpp
namespace vs2::game::player {
void player_anim_state_update(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B8E38, game::player::player_anim_state_update> player_anim_state_update{};
}  // namespace vs2::game::call

// anim_step.cpp
namespace vs2::game::player {
void player_step_anim(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BB42C, game::player::player_step_anim> player_step_anim{};
}  // namespace vs2::game::call

// anim_switch.cpp
namespace vs2::game::player {
void player_anim_switch(uint32_t record, uint32_t anim, uint32_t flags, float frame, float rate, float target,
                        ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA5A6, game::player::player_anim_switch> player_anim_switch{};
}  // namespace vs2::game::call

// block.cpp
namespace vs2::game::player {
void init_motion_block(uint32_t address);
void start_block_action(uint32_t address, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C095B16, game::player::init_motion_block> player_init_motion_block{};
inline constexpr GameFunction<0x0C095BF4, game::player::start_block_action> player_start_block_action{};
}  // namespace vs2::game::call

// calc.cpp
namespace vs2::game::player {
void player_set_ramp_dist(uint32_t record);
void player_calc_motion_speed(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F0AC8, game::player::player_set_ramp_dist> player_set_ramp_dist{};
inline constexpr GameFunction<0x0C0FFE22, game::player::player_calc_motion_speed> player_calc_motion_speed{};
}  // namespace vs2::game::call

// displacement_clamp.cpp
namespace vs2::game::player {
void clamp_displacement(camera::CameraRecord& cam,uint32_t table,uint32_t outX,uint32_t outY,float limit,float dx,float dy,
    float dz,uint32_t outZ);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A590, game::player::clamp_displacement> vec_clamp_length3{};
}  // namespace vs2::game::call

// facing_point.cpp
namespace vs2::game::player {
void motion_record_update_state(camera::CameraRecord& cam,ContextPointer context);
void motion_record_update_facing(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B9DA8, game::player::motion_record_update_state> motion_record_update_state{};
inline constexpr GameFunction<0x0C0BA93E, game::player::motion_record_update_facing> motion_record_update_facing{};
}  // namespace vs2::game::call

// follow_steps.cpp
namespace vs2::game::player {
void phase17_look_target(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078904, game::player::phase17_look_target> player_clamp_pos_58_24{};
}  // namespace vs2::game::call

// goal_post_heading.cpp
namespace vs2::game::player {
uint32_t heading_within_goal_posts(uint32_t player, uint32_t heading, uint32_t& out, uint32_t margin,
                                   ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F85BC, game::player::heading_within_goal_posts> player_heading_within_goal_posts{};
}  // namespace vs2::game::call

// heading_scales.cpp
namespace vs2::game::player {
void scale_by_heading(uint32_t record);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B3BC2, game::player::scale_by_heading> player_scale_by_heading{};
}  // namespace vs2::game::call

// heading_window.cpp
namespace vs2::game::player {
void team_set_heading_window(uint32_t record, ContextPointer context);
void team_fit_heading_window(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F07F0, game::player::team_set_heading_window> team_set_heading_window{};
inline constexpr GameFunction<0x0C0F0B5E, game::player::team_fit_heading_window> team_fit_heading_window{};
}  // namespace vs2::game::call

// init.cpp
namespace vs2::game::player {
void init_state_a(camera::CameraRecord& cam,ContextPointer context);
void init_state_b(camera::CameraRecord& cam,ContextPointer context);
void init_motion_state(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07725A, game::player::init_state_a> player_init_state_two_param_sets{};
inline constexpr GameFunction<0x0C077CA4, game::player::init_state_b> player_init_state_from_slot_record{};
inline constexpr GameFunction<0x0C077F18, game::player::init_motion_state> player_init_motion_state{};
}  // namespace vs2::game::call

// integrate.cpp
namespace vs2::game::player {
void start_second_row(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context);
int32_t row_verdict(uint32_t record, uint32_t other, ContextPointer context);
void advance_motion(uint32_t record, uint32_t player, ContextPointer context);
void evaluate_motion(uint32_t record, uint32_t force);
int32_t start_motion_row(uint32_t record, uint32_t player, ContextPointer context);
void count_settled(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B0570, game::player::start_second_row> player_start_second_motion_row{};
inline constexpr GameFunction<0x0C0B0F30, game::player::row_verdict> player_motion_row_verdict{};
inline constexpr GameFunction<0x0C0B1110, game::player::advance_motion> player_advance_motion{};
inline constexpr GameFunction<0x0C0B12B2, game::player::evaluate_motion> player_evaluate_motion{};
inline constexpr GameFunction<0x0C0B145A, game::player::start_motion_row> player_start_motion_row{};
inline constexpr GameFunction<0x0C0B1C30, game::player::count_settled> player_count_lane_settled{};
}  // namespace vs2::game::call

// kick_aim.cpp
namespace vs2::game::player {
void kick_aim_heading(uint32_t kick, uint32_t player, ContextPointer context);
void kick_adjust_flight(uint32_t kick, uint32_t player, uint32_t alternatePower, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F77C0, game::player::kick_aim_heading> player_kick_aim_heading{};
inline constexpr GameFunction<0x0C0F86FC, game::player::kick_adjust_flight> player_kick_adjust_flight{};
}  // namespace vs2::game::call

// kick_steering.cpp
namespace vs2::game::player {
void kick_steering(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F8DD8, game::player::kick_steering> kick_steering{};
}  // namespace vs2::game::call

// line_aim_point.cpp
namespace vs2::game::player {
void compute_aim_point(uint32_t record, float& xOut, float& zOut, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CA0EA, game::player::compute_aim_point> player_compute_aim_point{};
}  // namespace vs2::game::call

// list_dispatch.cpp
namespace vs2::game::player {
int32_t action_submit_dispatch(uint32_t player, ContextPointer context);
int32_t act_submit_vel_dispatch(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DAE5C, game::player::action_submit_dispatch> player_action_submit_dispatch{};
inline constexpr GameFunction<0x0C0DE800, game::player::act_submit_vel_dispatch> player_act_submit_vel_dispatch{};
}  // namespace vs2::game::call

// marker_frame.cpp
namespace vs2::game::player {
float motion_marker_frame(uint32_t motion);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06AE04, game::player::motion_marker_frame> motion_marker_frame{};
}  // namespace vs2::game::call

// mode_choice.cpp
namespace vs2::game::player {
int32_t player_choose_mode_e4(uint32_t /*unused*/, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD030, game::player::player_choose_mode_e4> player_choose_mode_e4{};
}  // namespace vs2::game::call

// motion.cpp
namespace vs2::game::player {
void player_count_kick_frames(camera::CameraRecord& cam,ContextPointer context);
int32_t player_anim_is_kick(uint32_t player);
int32_t player_can_move(uint32_t player, ContextPointer context);
int32_t player_anim_check(uint32_t flag, uint32_t record, ContextPointer context);
void player_set_target_pos(uint32_t player, uint32_t force, uint32_t value, float x, float z);
void player_set_speed(uint32_t player, uint32_t mode, uint32_t index, ContextPointer context);
float player_move_axis(uint32_t player, uint32_t axis, float& valueOut, float& stepOut, ContextPointer context);
float player_step_axis(uint32_t player, uint32_t axis, ContextPointer context);
float player_clamp_offset(uint32_t player, float x, float y, ContextPointer context);
int32_t player_get_axis_value(uint32_t player, ContextPointer context);
void player_ground_pos(uint32_t recordAddress, float& outX, float& outZ, ContextPointer context);
void advance_animation(uint32_t player);
void player_anim_set_frame(uint32_t player, float frame);
void player_shift_position(uint32_t player, float dx, float dz);
int32_t player_is_switch_candidate(uint32_t playerIndexAddress, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BAB3C, game::player::player_count_kick_frames> player_count_kick_frames{};
inline constexpr GameFunction<0x0C0BC3BC, game::player::player_anim_is_kick> player_anim_is_kick{};
inline constexpr GameFunction<0x0C0BC5A0, game::player::player_can_move> player_can_move{};
inline constexpr GameFunction<0x0C0BCE64, game::player::player_anim_check> player_anim_check{};
inline constexpr GameFunction<0x0C0C869C, game::player::player_set_target_pos> player_set_target_pos{};
inline constexpr GameFunction<0x0C0C9388, game::player::player_set_speed> player_set_speed{};
inline constexpr GameFunction<0x0C0C984A, game::player::player_move_axis> player_move_axis{};
inline constexpr GameFunction<0x0C0C9896, game::player::player_step_axis> player_step_axis{};
inline constexpr GameFunction<0x0C0C9992, game::player::player_clamp_offset> player_clamp_offset{};
inline constexpr GameFunction<0x0C0C9A04, game::player::player_get_axis_value> player_get_axis_value{};
inline constexpr GameFunction<0x0C0CA2DE, game::player::player_ground_pos> player_ground_pos{};
inline constexpr GameFunction<0x0C0DA72E, game::player::advance_animation> player_anim_step{};
inline constexpr GameFunction<0x0C0DA85E, game::player::player_anim_set_frame> player_anim_set_frame{};
inline constexpr GameFunction<0x0C0DADE4, game::player::player_shift_position> player_shift_position{};
inline constexpr GameFunction<0x0C0FF904, game::player::player_is_switch_candidate> player_is_switch_candidate{};
}  // namespace vs2::game::call

// offsets.cpp
namespace vs2::game::player {
float ease_motion_offsets(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079CB4, game::player::ease_motion_offsets> player_ease_motion_offsets{};
}  // namespace vs2::game::call

// particles.cpp
namespace vs2::game::player {
void spawn_motion_particles(uint32_t player, float x, float height, float z, float prevX, float prevHeight, float prevZ,
                            float scale);
void step_feet_and_particles(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09560E, game::player::spawn_motion_particles> player_spawn_motion_particles{};
inline constexpr GameFunction<0x0C0959B8, game::player::step_feet_and_particles> player_step_feet_and_particles{};
}  // namespace vs2::game::call

// partner_point.cpp
namespace vs2::game::player {
void player_partner_point(uint32_t player, uint32_t partner, float& outX, uint32_t& outZ, int8_t extended,
                          ContextPointer context);
int32_t player_choose_partner(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DBE40, game::player::player_partner_point> player_partner_point{};
inline constexpr GameFunction<0x0C10415C, game::player::player_choose_partner> player_choose_partner{};
}  // namespace vs2::game::call

// parts.cpp
namespace vs2::game::player {
void player_set_part_values(uint32_t record, uint32_t mask, uint32_t first, uint32_t second, float value,
                            uint16_t third);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DAE1E, game::player::player_set_part_values> player_set_part_values{};
}  // namespace vs2::game::call

// pitch_bounds.cpp
namespace vs2::game::player {
void shift_players_within_limits(ContextPointer context);
void shot_side_by_angle(uint32_t self, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07BB6A, game::player::shift_players_within_limits> player_shift_position_limits{};
inline constexpr GameFunction<0x0C0F84AC, game::player::shot_side_by_angle> player_clamp_lateral_pos_3_66{};
}  // namespace vs2::game::call

// pitch_limits.cpp
namespace vs2::game::player {
int32_t limit_target_point(uint32_t record, float& xAddress, float& zAddress, uint32_t kindArgument,
                           ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C8F74, game::player::limit_target_point> player_limit_target_point{};
}  // namespace vs2::game::call

// pose.cpp
namespace vs2::game::player {
void player_lookup_pose_indices(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DFFE8, game::player::player_lookup_pose_indices> player_lookup_pose_indices{};
}  // namespace vs2::game::call

// pose_blend.cpp
namespace vs2::game::player {
void pose_add_fading_offset(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AA548, game::player::pose_add_fading_offset> player_pose_add_fading_offset{};
}  // namespace vs2::game::call

// poses.cpp
namespace vs2::game::player {
void refresh_poses(ContextPointer context);
void snapshot_pose(uint32_t player, uint32_t mode);
void mirror_pose_x(uint32_t pose);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092784, game::player::refresh_poses> player_refresh_poses{};
inline constexpr GameFunction<0x0C0A87B8, game::player::snapshot_pose> player_snapshot_pose{};
inline constexpr GameFunction<0x0C0A8C1E, game::player::mirror_pose_x> player_mirror_pose_x{};
}  // namespace vs2::game::call

// predicted_heading.cpp
namespace vs2::game::player {
uint32_t predicted_ball_heading(uint32_t record, uint32_t frames, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E4E9A, game::player::predicted_ball_heading> player_predicted_ball_heading{};
}  // namespace vs2::game::call

// probe.cpp
namespace vs2::game::player {
void player_probe_pose(uint32_t player, uint32_t mask, float frame);
void player_probe_advance(uint32_t player, float endFrame);
void player_probe_advance_unscaled(uint32_t source, uint32_t anim, uint32_t flags, uint32_t heading, float startFrame,
                                   float endFrame, float x, float z);
void player_probe_advance_masked(uint32_t player, uint32_t mask, float endFrame);
void player_probe_run(uint32_t source, uint32_t anim, uint32_t flags, uint32_t mask, float startFrame, float endFrame,
                      float x, float z, float scaleX, float scaleZ, uint32_t heading, uint32_t advance,
                      ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA884, game::player::player_probe_pose> player_probe_pose{};
inline constexpr GameFunction<0x0C0DA91A, game::player::player_probe_advance> player_probe_advance{};
inline constexpr GameFunction<0x0C0DA958, game::player::player_probe_advance_unscaled> player_probe_advance_unscaled{};
inline constexpr GameFunction<0x0C0DA97A, game::player::player_probe_advance_masked> player_probe_advance_masked{};
inline constexpr GameFunction<0x0C0DA9DC, game::player::player_probe_run> player_probe_run{};
}  // namespace vs2::game::call

// probe_to_limit.cpp
namespace vs2::game::player {
void probe_advance_to_anim_limit(uint32_t probe, uint32_t player, uint32_t heading, float limit, float x, float z,
                                 ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C068308, game::player::probe_advance_to_anim_limit> player_probe_advance_to_anim_limit{};
}  // namespace vs2::game::call

// row_followup.cpp
namespace vs2::game::player {
void row_followup_update(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B34CC, game::player::row_followup_update> ball_motion_row_followup_update{};
}  // namespace vs2::game::call

// scales.cpp
namespace vs2::game::player {
void player_compute_motion_scales(uint32_t keys, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F05A8, game::player::player_compute_motion_scales> player_compute_motion_scales{};
}  // namespace vs2::game::call

// snapshot_rotate.cpp
namespace vs2::game::player {
void snapshot_rotate_to_heading(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AA5B8, game::player::snapshot_rotate_to_heading> player_snapshot_rotate_to_heading{};
}  // namespace vs2::game::call

// speed_rows.cpp
namespace vs2::game::player {
void choose_speed_rows(uint32_t player, uint32_t flagsArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CA826, game::player::choose_speed_rows> player_choose_speed_rows{};
}  // namespace vs2::game::call

// speed_tables.cpp
namespace vs2::game::player {
void player_load_speed_tables(uint32_t player, uint32_t whichArgument, uint32_t rowArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C93E4, game::player::player_load_speed_tables> player_load_speed_tables{};
}  // namespace vs2::game::call

// state_entries.cpp
namespace vs2::game::player {
void player_enter_state_12(camera::CameraRecord& cam,ContextPointer context);
void player_enter_state_21(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B9ED0, game::player::player_enter_state_12> player_enter_state_12{};
inline constexpr GameFunction<0x0C0B9F40, game::player::player_enter_state_21> player_enter_state_21{};
}  // namespace vs2::game::call

// state_refresh.cpp
namespace vs2::game::player {
void ai_state_frame_refresh(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E5F60, game::player::ai_state_frame_refresh> ai_state_frame_refresh{};
}  // namespace vs2::game::call

// step.cpp
namespace vs2::game::player {
void player_step_motion(uint32_t player, float& outX, float& outZ, ContextPointer context);
void player_step_counter_at_boundary(uint32_t player, int8_t& counter, ContextPointer context);
void player_step_cover_correction(uint32_t ai, float& outX, float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C97B6, game::player::player_step_motion> player_step_motion{};
inline constexpr GameFunction<0x0C0C9B92, game::player::player_step_counter_at_boundary> player_step_counter_at_boundary{};
inline constexpr GameFunction<0x0C0C9C64, game::player::player_step_cover_correction> player_step_cover_correction{};
}  // namespace vs2::game::call

// step_scales.cpp
namespace vs2::game::player {
void player_update_step_scales(uint32_t source, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EFF76, game::player::player_update_step_scales> player_update_step_scales{};
}  // namespace vs2::game::call

// step_target.cpp
namespace vs2::game::player {
int32_t player_set_step_target(uint32_t record, uint32_t ai, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F263C, game::player::player_set_step_target> player_set_step_target{};
}  // namespace vs2::game::call

// submit.cpp
namespace vs2::game::player {
void player_move_to(uint32_t player, uint32_t mode, uint32_t value, uint32_t boundsKind, float x, float z);
void player_move_to_refined(uint32_t player, uint32_t mode, uint32_t value, uint32_t boundsKind, float x, float z,
                            int8_t refineKind);
int32_t player_check_slot(uint32_t player);
void player_act_submit_record_point(uint32_t player, ContextPointer context);
int32_t player_act_walk_if_mate_near(uint32_t player, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C86E4, game::player::player_move_to> player_move_to{};
inline constexpr GameFunction<0x0C0C873C, game::player::player_move_to_refined> player_move_to_refined{};
inline constexpr GameFunction<0x0C0DBBBA, game::player::player_check_slot> player_check_slot{};
inline constexpr GameFunction<0x0C0DE87A, game::player::player_act_submit_record_point> player_act_submit_record_point{};
inline constexpr GameFunction<0x0C0DF174, game::player::player_act_walk_if_mate_near> player_act_walk_if_mate_near{};
}  // namespace vs2::game::call

// target.cpp
namespace vs2::game::player {
void resolve_target_position(uint32_t player, ContextPointer context);
int32_t replay_action_target(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DE188, game::player::resolve_target_position> player_resolve_target_position{};
inline constexpr GameFunction<0x0C0DE3B0, game::player::replay_action_target> player_replay_action_target{};
}  // namespace vs2::game::call

// target_heading.cpp
namespace vs2::game::player {
void player_action_step(camera::CameraRecord& cam,int32_t limit,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BA2A4, game::player::player_action_step> player_action_step{};
}  // namespace vs2::game::call

// target_point.cpp
namespace vs2::game::player {
void ai_set_target_point_refined(uint32_t ai, uint32_t mode, uint32_t value, uint32_t kindArgument, float x, float z,
                                 ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C87A4, game::player::ai_set_target_point_refined> ai_set_target_point_refined{};
}  // namespace vs2::game::call

// targets.cpp
namespace vs2::game::player {
void player_accumulate_stats(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1006C6, game::player::player_accumulate_stats> player_accumulate_stats{};
}  // namespace vs2::game::call

// turn_class.cpp
namespace vs2::game::player {
uint32_t turn_class_from_heading_delta(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0791DC, game::player::turn_class_from_heading_delta> player_turn_class_from_heading_delta{};
}  // namespace vs2::game::call

// turn_limits.cpp
namespace vs2::game::player {
void player_turn_limits(uint32_t player, uint32_t anim, uint32_t& lowOut, uint32_t& highOut, uint32_t side,
                        uint32_t variant, ContextPointer context);
int32_t player_clamp_turn(uint32_t record, uint32_t value, int32_t low, int32_t high, uint32_t side,
                          ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F7E9A, game::player::player_turn_limits> player_turn_limits{};
inline constexpr GameFunction<0x0C0F8110, game::player::player_clamp_turn> player_clamp_turn{};
}  // namespace vs2::game::call

// turn_request.cpp
namespace vs2::game::player {
int32_t turn_request_from_ball(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07905A, game::player::turn_request_from_ball> player_turn_request_from_ball{};
}  // namespace vs2::game::call

// velocity_clamp.cpp
namespace vs2::game::player {
void clamp_velocity(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A2A8, game::player::clamp_velocity> player_step_toward_target_clamped{};
}  // namespace vs2::game::call

// velocity_step.cpp
namespace vs2::game::player {
void step_toward_target_limited(camera::CameraRecord& cam,float limit);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079E64, game::player::step_toward_target_limited> player_step_toward_target_limited{};
}  // namespace vs2::game::call

// target_point_adjust.cpp
namespace vs2::game::player {
void adjust_point_angle(uint32_t ai, float& outX, float& outZ, float x, float z, ContextPointer context);
void adjust_point_marked(uint32_t ai, float& outX, float& outZ, float x, float z, ContextPointer context);
void adjust_point_near(uint32_t ai, float& outX, float& outZ, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C8930, game::player::adjust_point_angle> player_adjust_point_angle{};
inline constexpr GameFunction<0x0C0C8C68, game::player::adjust_point_marked> player_adjust_point_clamp{};
inline constexpr GameFunction<0x0C0C8DCC, game::player::adjust_point_near> player_adjust_point_near{};
}  // namespace vs2::game::call
