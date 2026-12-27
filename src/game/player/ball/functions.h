// Functions of src/game/player/ball that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"

// action_generic.cpp
namespace vs2::game::player {
void start_action_generic(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AD808, game::player::start_action_generic> ball_start_action_generic{};
}  // namespace vs2::game::call

// action_launch_vector.cpp
namespace vs2::game::player {
void ball_action_set_launch_vector(uint32_t action, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B1FB0, game::player::ball_action_set_launch_vector> ball_action_set_launch_vector{};
}  // namespace vs2::game::call

// action_setup.cpp
namespace vs2::game::player {
uint32_t action_setup_main(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AEA2C, game::player::action_setup_main> ball_action_setup_main{};
}  // namespace vs2::game::call

// action_start.cpp
namespace vs2::game::player {
void start_ball_action_turned(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context);
void ball_action_heading(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B039C, game::player::start_ball_action_turned> ball_start_action_turned{};
inline constexpr GameFunction<0x0C0B0D3A, game::player::ball_action_heading> ball_action_heading{};
}  // namespace vs2::game::call

// action_turn.cpp
namespace vs2::game::player {
void start_ball_action_with_turn(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B0094, game::player::start_ball_action_with_turn> ball_start_action_with_turn{};
}  // namespace vs2::game::call

// actions.cpp
namespace vs2::game::player {
void answer_handover(uint32_t player, ContextPointer context);
void request_close_to_active(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B8372, game::player::answer_handover> player_answer_handover{};
inline constexpr GameFunction<0x0C0B9A3C, game::player::request_close_to_active> player_request_close_to_active{};
}  // namespace vs2::game::call

// approach.cpp
namespace vs2::game::player {
int32_t ball_approach_choice(uint32_t player, uint32_t angle, uint32_t& sequence, float& outX, float x, float z,
                             float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E21C0, game::player::ball_approach_choice> ball_approach_choice{};
}  // namespace vs2::game::call

// ball.cpp
namespace vs2::game::player {
int32_t ball_classify_action(uint32_t first, uint32_t second);
int32_t ball_classify_action_coarse(uint32_t first, uint32_t second);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B1D92, game::player::ball_classify_action> ball_classify_action{};
inline constexpr GameFunction<0x0C0B1EDE, game::player::ball_classify_action_coarse> ball_classify_action_coarse{};
}  // namespace vs2::game::call

// ball_to_entry_heading.cpp
namespace vs2::game::player {
uint32_t entry_heading(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B140C, game::player::entry_heading> ball_entry_heading{};
}  // namespace vs2::game::call

// contact_anim.cpp
namespace vs2::game::player {
uint32_t ball_contact_anim_for_point(uint32_t player, uint32_t& mirrorOut, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B5226, game::player::ball_contact_anim_for_point> ball_contact_anim_for_point{};
}  // namespace vs2::game::call

// entry_aim.cpp
namespace vs2::game::player {
int32_t aim_entry_point(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B19A4, game::player::aim_entry_point> ball_aim_entry_point{};
}  // namespace vs2::game::call

// entry_boost.cpp
namespace vs2::game::player {
void boost_entry_speed(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B16A6, game::player::boost_entry_speed> ball_boost_entry_speed{};
}  // namespace vs2::game::call

// entry_delegate.cpp
namespace vs2::game::player {
void entry_target_delegate(uint32_t record, float rating, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B539E, game::player::entry_target_delegate> ball_entry_target_delegate{};
}  // namespace vs2::game::call

// entry_distance_swap.cpp
namespace vs2::game::player {
void entry_distance_action_swap(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B1578, game::player::entry_distance_action_swap> ball_entry_distance_action_swap{};
}  // namespace vs2::game::call

// entry_fallback.cpp
namespace vs2::game::player {
void entry_select_player_fallback(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B22E2, game::player::entry_select_player_fallback> ball_entry_select_player_fallback{};
}  // namespace vs2::game::call

// entry_heading.cpp
namespace vs2::game::player {
int32_t entry_heading_allowed(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B3C74, game::player::entry_heading_allowed> ball_entry_heading_allowed{};
}  // namespace vs2::game::call

// entry_lane.cpp
namespace vs2::game::player {
void check_entry_lane(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B0A8C, game::player::check_entry_lane> ball_check_entry_lane{};
}  // namespace vs2::game::call

// entry_target.cpp
namespace vs2::game::player {
void ball_entry_target_update(uint32_t ai, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B4EC0, game::player::ball_entry_target_update> ball_entry_target_update{};
}  // namespace vs2::game::call

// focus_heading.cpp
namespace vs2::game::player {
void focus_choose_heading(uint32_t focus, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EFACA, game::player::focus_choose_heading> focus_choose_heading{};
}  // namespace vs2::game::call

// goal_frame_collision.cpp
namespace vs2::game::ball {
int32_t collide_goal_frame(uint32_t ball, float goalX, float postZ, ContextPointer context);
}  // namespace vs2::game::ball
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0750AC, game::ball::collide_goal_frame> ball_collide_goal_frame{};
}  // namespace vs2::game::call

// goal_line_target.cpp
namespace vs2::game::player {
int32_t goal_line_target(uint32_t ai, uint32_t player, float& outX, float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B3E90, game::player::goal_line_target> ball_goal_line_target{};
}  // namespace vs2::game::call

// goal_net.cpp
namespace vs2::game::player {
void step_goal_nets(ContextPointer context, uint32_t objectAddress, float goalLineX, float topDepth, float groundDepth,
                    float postZ);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C073996, game::player::step_goal_nets> ball_step_goal_nets{};
}  // namespace vs2::game::call

// heading_window.cpp
namespace vs2::game::player {
void clamp_heading_to_window(uint32_t record, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B22A2, game::player::clamp_heading_to_window> ball_clamp_heading_to_window{};
}  // namespace vs2::game::call

// kick.cpp
namespace vs2::game::player {
int32_t may_take_ball(uint32_t request, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BCEC4, game::player::may_take_ball> player_may_take_ball{};
}  // namespace vs2::game::call

// kick_heading.cpp
namespace vs2::game::player {
int32_t ball_travel_aligned(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD3B8, game::player::ball_travel_aligned> player_ball_travel_aligned{};
}  // namespace vs2::game::call

// kick_update.cpp
namespace vs2::game::player {
void kick_speed_a(uint32_t record, uint32_t player, ContextPointer context);
void kick_angle_b(uint32_t record, uint32_t player, ContextPointer context);
void kick_term_c(uint32_t record, uint32_t player, ContextPointer context);
void kick_record_update(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F6358, game::player::kick_speed_a> player_kick_speed_by_object_kind{};
inline constexpr GameFunction<0x0C0F67C8, game::player::kick_angle_b> player_kick_angle_by_skill_and_power{};
inline constexpr GameFunction<0x0C0F6EF2, game::player::kick_term_c> player_kick_curve_term_by_power{};
inline constexpr GameFunction<0x0C0F72E8, game::player::kick_record_update> player_kick_record_update{};
}  // namespace vs2::game::call

// launch_aim.cpp
namespace vs2::game::player {
void pair_launch_aim(uint32_t controller, int16_t& headingOut, int16_t& turnOut, float& speedOut,
                     ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3AC4, game::player::pair_launch_aim> ai_pair_launch_aim{};
}  // namespace vs2::game::call

// lead_point.cpp
namespace vs2::game::player {
void receiver_lead_point(uint32_t passerIndex, uint32_t receiverIndex, uint32_t& outX, uint32_t& outZ,
                         ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CA3CE, game::player::receiver_lead_point> player_receiver_lead_point{};
}  // namespace vs2::game::call

// neighbours_action.cpp
namespace vs2::game::player {
void set_action_request_record(ContextPointer context);
void request_neighbours_action(int8_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B9726, game::player::set_action_request_record> ball_set_action_request_record{};
inline constexpr GameFunction<0x0C0B9752, game::player::request_neighbours_action> ball_request_neighbours_action{};
}  // namespace vs2::game::call

// object_traits.cpp
namespace vs2::game::player {
int32_t player_object_trait_set(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD338, game::player::player_object_trait_set> player_object_trait_set{};
}  // namespace vs2::game::call

// pass.cpp
namespace vs2::game::player {
int32_t player_can_act(uint32_t player, ContextPointer context);
int32_t player_run_event_action(uint32_t player, uint32_t number, ContextPointer context);
void player_ai_cancel_invalid_pass(uint32_t ai, ContextPointer context);
void player_ai_update_pass_wait(uint32_t ai, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD282, game::player::player_can_act> player_can_act{};
inline constexpr GameFunction<0x0C0DBDC4, game::player::player_run_event_action> player_run_event_action{};
inline constexpr GameFunction<0x0C0E718C, game::player::player_ai_cancel_invalid_pass> player_ai_cancel_invalid_pass{};
inline constexpr GameFunction<0x0C0E7532, game::player::player_ai_update_pass_wait> player_ai_update_pass_wait{};
}  // namespace vs2::game::call

// pass_code13.cpp
namespace vs2::game::player {
void ball_pass_code13_update(uint32_t ai, uint32_t player, ContextPointer context);
void ball_pass_special_action_update(uint32_t ai, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B5750, game::player::ball_pass_code13_update> ball_pass_code13_update{};
inline constexpr GameFunction<0x0C0B599A, game::player::ball_pass_special_action_update> ball_pass_special_action_update{};
}  // namespace vs2::game::call

// pass_scan.cpp
namespace vs2::game::player {
void ball_pass_scan(uint32_t ai, uint32_t player, ContextPointer context);
void ball_pass_scan_evaluate_mate(uint32_t ai, uint32_t player, uint32_t mate, float& bestValue, float slope,
                                  float distance, float x, float z, int32_t& bestTurn, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B436E, game::player::ball_pass_scan> ball_pass_scan{};
inline constexpr GameFunction<0x0C0B4704, game::player::ball_pass_scan_evaluate_mate> ball_pass_scan_evaluate_mate{};
}  // namespace vs2::game::call

// pass_state.cpp
namespace vs2::game::player {
int32_t pass_state_code(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B072E, game::player::pass_state_code> ai_pass_state_code{};
}  // namespace vs2::game::call

// pos.cpp
namespace vs2::game::player {
void ball_store_predicted_pos(uint32_t ball, uint32_t angle, float radius, float baseA, float baseB);
void polar_point_around_world_ref(uint32_t ball, uint32_t angle, float radius, ContextPointer context);
int32_t ball_owner_is_known(uint32_t ball);
void reset_ball_after_take(uint32_t ball, uint32_t player, ContextPointer context);
int32_t is_valid_ball_target(uint32_t ball, uint32_t player, ContextPointer context);
uint32_t frame_check_target(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B0C74, game::player::ball_store_predicted_pos> ball_store_predicted_pos{};
inline constexpr GameFunction<0x0C0B0CE4, game::player::polar_point_around_world_ref> player_polar_point_around_world_ref{};
inline constexpr GameFunction<0x0C0B192A, game::player::ball_owner_is_known> player_ball_owner_is_known{};
inline constexpr GameFunction<0x0C0B1CCC, game::player::reset_ball_after_take> player_reset_ball_after_take{};
inline constexpr GameFunction<0x0C0B1F12, game::player::is_valid_ball_target> player_is_valid_ball_target{};
inline constexpr GameFunction<0x0C0BAA86, game::player::frame_check_target> player_frame_check_target{};
}  // namespace vs2::game::call

// post_aim_offset.cpp
namespace vs2::game::player {
int32_t shot_apply_post_aim(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F5F84, game::player::shot_apply_post_aim> shot_apply_post_aim{};
}  // namespace vs2::game::call

// reach.cpp
namespace vs2::game::player {
int32_t may_go_for_ball(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F8188, game::player::may_go_for_ball> player_may_go_for_ball{};
}  // namespace vs2::game::call

// request.cpp
namespace vs2::game::player {
void player_request_action_with_bit(uint32_t owner, uint32_t second, uint32_t third, uint32_t fourth);
int32_t player_request_table_action(uint32_t code, ContextPointer context);
int32_t player_request_action_with_mates(uint32_t code, ContextPointer context);
void player_request_pair_restart(uint32_t first_index, uint32_t second_index, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B5A7E, game::player::player_request_action_with_bit> player_request_action_with_bit{};
inline constexpr GameFunction<0x0C0B5B98, game::player::player_request_table_action> player_request_table_action{};
inline constexpr GameFunction<0x0C0B5C7A, game::player::player_request_action_with_mates> player_request_action_with_mates{};
inline constexpr GameFunction<0x0C0B809C, game::player::player_request_pair_restart> player_request_pair_restart{};
}  // namespace vs2::game::call

// shot_aim.cpp
namespace vs2::game::player {
void shot_choose_aim(uint32_t record, uint32_t player, ContextPointer context);
void shot_adjust_aim(uint32_t record, uint32_t player, ContextPointer context);
int32_t shot_post_aim(uint32_t player, uint32_t kind, float& out, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F5A9C, game::player::shot_choose_aim> shot_choose_aim{};
inline constexpr GameFunction<0x0C0F5CBA, game::player::shot_adjust_aim> shot_adjust_aim{};
inline constexpr GameFunction<0x0C0F602E, game::player::shot_post_aim> shot_post_aim{};
}  // namespace vs2::game::call

// side_code.cpp
namespace vs2::game::player {
int32_t entry_side_code(uint32_t mode, uint32_t targetArgument, uint32_t actorArgument, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AD9C8, game::player::entry_side_code> ball_entry_side_code{};
}  // namespace vs2::game::call

// window_clamp.cpp
namespace vs2::game::player {
void clamp_angle_to_window(uint32_t player, uint32_t angle, uint32_t kind);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B21A2, game::player::clamp_angle_to_window> player_clamp_angle_to_window{};
}  // namespace vs2::game::call
