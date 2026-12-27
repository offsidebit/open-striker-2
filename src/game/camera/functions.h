// Functions of src/game/camera that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera_record.h"

// camera.cpp
namespace vs2::game::camera {
void basis_update();
int32_t outside_zone(float x, float y);
void pick_parameter(CameraRecord& cam);
int32_t state_limit(CameraRecord& cam);
int32_t aim_at_point(ContextPointer context, int32_t index, float x, float z);
void set_fov(int32_t fov);
float focal_length();
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02BB10, game::camera::basis_update> camera_basis_update{};
inline constexpr GameFunction<0x0C07A436, game::camera::outside_zone> camera_outside_zone{};
inline constexpr GameFunction<0x0C0BA036, game::camera::pick_parameter> camera_pick_state_param{};
inline constexpr GameFunction<0x0C0BA23E, game::camera::state_limit> camera_state_limit{};
inline constexpr GameFunction<0x0C0DCB08, game::camera::aim_at_point> camera_aim_at_point{};
inline constexpr GameFunction<0x0C11476A, game::camera::set_fov> camera_set_fov{};
inline constexpr GameFunction<0x0C1147B6, game::camera::focal_length> camera_get_focal{};
}  // namespace vs2::game::call

// clock_path.cpp
namespace vs2::game::camera {
void camera_clock_keyframe_path(uint32_t camera, ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D2E6C, game::camera::camera_clock_keyframe_path> camera_clock_keyframe_path{};
}  // namespace vs2::game::call

// flare_chain.cpp
namespace vs2::game::camera {
void draw_flare_chain(ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09070A, game::camera::draw_flare_chain> camera_draw_flare_chain{};
}  // namespace vs2::game::call

// follow.cpp
namespace vs2::game::camera {
void smooth_follow(ContextPointer context,CameraRecord& cam,float dead_zone);
void update_target_pose(ContextPointer context,CameraRecord& cam);
void follow_ball(ContextPointer context,CameraRecord& cam);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079968, game::camera::smooth_follow> camera_smooth_follow{};
inline constexpr GameFunction<0x0C0BA0EC, game::camera::update_target_pose> camera_pick_follow_target{};
inline constexpr GameFunction<0x0C0D2000, game::camera::follow_ball> ball_follower_update{};
}  // namespace vs2::game::call

// follow_player_target.cpp
namespace vs2::game::camera {
void replay_adjust_toward_player(CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D76B8, game::camera::replay_adjust_toward_player> camera_replay_adjust_toward_player{};
}  // namespace vs2::game::call

// framing.cpp
namespace vs2::game::camera {
void update_framing(ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E0660, game::camera::update_framing> camera_update_framing{};
}  // namespace vs2::game::call

// goal_view.cpp
namespace vs2::game::camera {
float update_pitch(CameraRecord& cam);
int32_t goal_mouth_off_screen(ContextPointer context,CameraRecord& cam);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078BD4, game::camera::update_pitch> camera_update_pitch{};
inline constexpr GameFunction<0x0C07A4B4, game::camera::goal_mouth_off_screen> camera_goal_mouth_off_screen{};
}  // namespace vs2::game::call

// ground_projection.cpp
namespace vs2::game::camera {
void build_ground_projection(float height, float x, float z);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DCC18, game::camera::build_ground_projection> mtx_build_ground_projection{};
}  // namespace vs2::game::call

// null_table_dispatch.cpp
namespace vs2::game::camera {
void dispatch_through_null_table(uint32_t modePointer);
void dispatch_through_null_table_duplicate(uint32_t modePointer, float fraction);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02BC30, game::camera::dispatch_through_null_table> camera_unused_code_mode_dispatch_through_null_table{};
inline constexpr GameFunction<0x0C02BCA0, game::camera::dispatch_through_null_table_duplicate> camera_unused_code_mode_dispatch_through_null_table_duplicate{};
}  // namespace vs2::game::call

// projection.cpp
namespace vs2::game::camera {
float project_point(uint32_t view, float& outScreenX, float& outScreenY, float x, float y, float z,
                    float depthOffset, float focal);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10CE0C, game::camera::project_point> camera_project_point{};
}  // namespace vs2::game::call

// projection_update.cpp
namespace vs2::game::camera {
void update_projection();
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1147FC, game::camera::update_projection> camera_update_projection{};
}  // namespace vs2::game::call

// replay_director.cpp
namespace vs2::game::camera {
float place_camera_toward(CameraRecord& cam,float x,float y,float z,float distance);
void replay_shot_step(CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D33E0, game::camera::place_camera_toward> camera_replay_place_toward{};
inline constexpr GameFunction<0x0C0D3480, game::camera::replay_shot_step> camera_replay_shot_step{};
}  // namespace vs2::game::call

// target_classify.cpp
namespace vs2::game::camera {
void classify_target(CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0794AE, game::camera::classify_target> camera_classify_target{};
}  // namespace vs2::game::call

// view.cpp
namespace vs2::game::camera {
void look_at(uint32_t eye, uint32_t target, uint32_t rollArgument);
void select_matrix_stack(uint32_t stack);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028E10, game::camera::look_at> camera_look_at{};
inline constexpr GameFunction<0x0C029370, game::camera::select_matrix_stack> camera_select_matrix_stack{};
}  // namespace vs2::game::call

// view_angles.cpp
namespace vs2::game::camera {
void set_view_angles(ContextPointer context, uint32_t heading, uint32_t elevation, uint32_t preset);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DE00A, game::camera::set_view_angles> cam_set_view_offsets{};
}  // namespace vs2::game::call

// view_reset.cpp
namespace vs2::game::camera {
void reset_defaults();
void reset_for_display_block(ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08E836, game::camera::reset_defaults> camera_reset_defaults{};
inline constexpr GameFunction<0x0C092F84, game::camera::reset_for_display_block> camera_reset_for_display_block{};
}  // namespace vs2::game::call

// action_view.cpp
namespace vs2::game::camera {
uint32_t action_view_player(camera::CameraRecord& cam,ContextPointer context);
float action_view_height(uint32_t player,camera::CameraRecord& cam,ContextPointer context);
void count_kick_frames(camera::CameraRecord& cam,ContextPointer context);
void choose_action_stance(camera::CameraRecord& cam,ContextPointer context);
int32_t queue_heading(camera::CameraRecord& cam,ContextPointer context);
void face_action(camera::CameraRecord& cam,ContextPointer context);
void enter_action_view(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BAA86, game::camera::action_view_player> camera_action_view_player{};
inline constexpr GameFunction<0x0C0BAB74, game::camera::action_view_height> camera_action_view_height{};
inline constexpr GameFunction<0x0C0BAB3C, game::camera::count_kick_frames> camera_count_kick_frames{};
inline constexpr GameFunction<0x0C0BA7F4, game::camera::choose_action_stance> camera_choose_action_stance{};
inline constexpr GameFunction<0x0C0BA760, game::camera::queue_heading> camera_queue_heading{};
inline constexpr GameFunction<0x0C0BA93E, game::camera::face_action> camera_face_action{};
inline constexpr GameFunction<0x0C0B9DA8, game::camera::enter_action_view> camera_enter_action_view{};
}  // namespace vs2::game::call

// aim_offsets.cpp
namespace vs2::game::camera {
float ease_aim_offsets(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079CB4, game::camera::ease_aim_offsets> camera_ease_aim_offsets{};
}  // namespace vs2::game::call

// eye_update.cpp
namespace vs2::game::camera {
void update_eye(camera::CameraRecord& cam);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079F2C, game::camera::update_eye> camera_update_eye{};
}  // namespace vs2::game::call

// follow_player.cpp
namespace vs2::game::camera {
void follow_aim_target(camera::CameraRecord& cam,float limit);
void follow_player_step(camera::CameraRecord& cam,float value,uint32_t holdTime,uint32_t byte95,uint32_t byte102,
    ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0789A0, game::camera::follow_aim_target> camera_follow_aim_target{};
inline constexpr GameFunction<0x0C0789CC, game::camera::follow_player_step> camera_follow_player_step{};
}  // namespace vs2::game::call

// follow_states.cpp
namespace vs2::game::camera {
void phase_17_eye(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078904, game::camera::phase_17_eye> camera_phase_17_eye{};
}  // namespace vs2::game::call

// record_ops.cpp
namespace vs2::game::camera {
void set_state(camera::CameraRecord& cam,uint32_t state);
void clear_follow_flags(camera::CameraRecord& cam);
void reset_motion(camera::CameraRecord& cam);
void start_hold(camera::CameraRecord& cam,uint32_t byteValue,uint32_t halfValue);
void reset_turn(camera::CameraRecord& cam);
void aim_point(camera::CameraRecord& cam,float& outX,float& outY,float& outZ);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C076ED4, game::camera::set_state> camera_set_state{};
inline constexpr GameFunction<0x0C076FE4, game::camera::clear_follow_flags> camera_clear_follow_flags{};
inline constexpr GameFunction<0x0C076EDC, game::camera::reset_motion> camera_reset_motion{};
inline constexpr GameFunction<0x0C078BA8, game::camera::start_hold> camera_start_hold{};
inline constexpr GameFunction<0x0C0793BC, game::camera::reset_turn> camera_reset_turn{};
inline constexpr GameFunction<0x0C07A406, game::camera::aim_point> camera_get_aim_point{};
}  // namespace vs2::game::call

// replay_entry.cpp
namespace vs2::game::camera {
void enter_replay_shot(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D2AB8, game::camera::enter_replay_shot> camera_enter_replay_shot{};
}  // namespace vs2::game::call

// state_dispatch.cpp
namespace vs2::game::camera {
void dispatch_state(camera::CameraRecord& cam,ContextPointer context);
void advance_state_counters(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C077154, game::camera::dispatch_state> camera_dispatch_state{};
inline constexpr GameFunction<0x0C07702C, game::camera::advance_state_counters> camera_advance_state_counters{};
}  // namespace vs2::game::call

// state_entries.cpp
namespace vs2::game::camera {
void enter_focus_player_view(camera::CameraRecord& cam,ContextPointer context);
void enter_state_3_or_4(camera::CameraRecord& cam,ContextPointer context);
void enter_state_5(camera::CameraRecord& cam,ContextPointer context);
void enter_state_6(camera::CameraRecord& cam);
void enter_state_7(camera::CameraRecord& cam,ContextPointer context);
void enter_state_8(camera::CameraRecord& cam);
void enter_time_up_view(camera::CameraRecord& cam,ContextPointer context);
void enter_period_end_view(camera::CameraRecord& cam);
void enter_free_follow(camera::CameraRecord& cam);
void enter_timed_orbit(camera::CameraRecord& cam,ContextPointer context);
void enter_centre_swoop(camera::CameraRecord& cam,ContextPointer context);
void enter_ball_marker_view(camera::CameraRecord& cam);
void enter_timed_track(camera::CameraRecord& cam);
void enter_timed_shots(camera::CameraRecord& cam);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B9DEA, game::camera::enter_focus_player_view> camera_enter_focus_player_view{};
inline constexpr GameFunction<0x0C077FDA, game::camera::enter_state_3_or_4> camera_enter_state_3_or_4{};
inline constexpr GameFunction<0x0C07808C, game::camera::enter_state_5> camera_enter_state_5{};
inline constexpr GameFunction<0x0C0780D2, game::camera::enter_state_6> camera_enter_state_6{};
inline constexpr GameFunction<0x0C0781F6, game::camera::enter_state_7> camera_enter_state_7{};
inline constexpr GameFunction<0x0C0782F2, game::camera::enter_state_8> camera_enter_state_8{};
inline constexpr GameFunction<0x0C0B9ED0, game::camera::enter_time_up_view> camera_enter_time_up_view{};
inline constexpr GameFunction<0x0C0B9F40, game::camera::enter_period_end_view> camera_enter_period_end_view{};
inline constexpr GameFunction<0x0C077F18, game::camera::enter_free_follow> camera_enter_free_follow{};
inline constexpr GameFunction<0x0C07725A, game::camera::enter_timed_orbit> camera_enter_timed_orbit{};
inline constexpr GameFunction<0x0C077CA4, game::camera::enter_centre_swoop> camera_enter_centre_swoop{};
inline constexpr GameFunction<0x0C078378, game::camera::enter_ball_marker_view> camera_enter_ball_marker_view{};
inline constexpr GameFunction<0x0C0775E8, game::camera::enter_timed_track> camera_enter_timed_track{};
inline constexpr GameFunction<0x0C077870, game::camera::enter_timed_shots> camera_enter_timed_shots{};
}  // namespace vs2::game::call

// steering.cpp
namespace vs2::game::camera {
void set_aim_target(camera::CameraRecord& cam,float x,float y,float z,ContextPointer context);
void step_aim(camera::CameraRecord& cam,float limit);
void step_eye(camera::CameraRecord& cam);
void steer_step(camera::CameraRecord& cam,uint32_t table,uint32_t outX,uint32_t outY,float limit,float dx,float dy,
    float dz,uint32_t outZ);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079B6A, game::camera::set_aim_target> camera_set_aim_target{};
inline constexpr GameFunction<0x0C079E64, game::camera::step_aim> camera_step_aim{};
inline constexpr GameFunction<0x0C07A2A8, game::camera::step_eye> camera_step_eye{};
inline constexpr GameFunction<0x0C07A590, game::camera::steer_step> camera_steer_step{};
}  // namespace vs2::game::call

// step_frame.cpp
namespace vs2::game::camera {
void step_frame(camera::CameraRecord& cam);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C077230, game::camera::step_frame> camera_step_frame{};
}  // namespace vs2::game::call

// target_heading.cpp
namespace vs2::game::camera {
int32_t target_heading(camera::CameraRecord& cam,ContextPointer context);
void timed_heading(camera::CameraRecord& cam,int32_t limit,ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078EB4, game::camera::target_heading> camera_target_heading{};
inline constexpr GameFunction<0x0C0BA2A4, game::camera::timed_heading> camera_timed_heading{};
}  // namespace vs2::game::call

// turn.cpp
namespace vs2::game::camera {
int32_t turn_heading(camera::CameraRecord& cam,ContextPointer context);
uint32_t turn_from_owner_heading(camera::CameraRecord& cam,ContextPointer context);
int32_t turn_from_ball(camera::CameraRecord& cam,ContextPointer context);
int32_t turn_limit_near_corner(camera::CameraRecord& cam,int32_t limit,float x,float z);
int32_t turn_along_curve(camera::CameraRecord& cam,uint32_t request);
void start_turn(camera::CameraRecord& cam,int32_t second,int32_t first);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C078E6C, game::camera::turn_heading> camera_turn_heading{};
inline constexpr GameFunction<0x0C0791DC, game::camera::turn_from_owner_heading> camera_turn_from_owner_heading{};
inline constexpr GameFunction<0x0C07905A, game::camera::turn_from_ball> camera_turn_from_ball{};
inline constexpr GameFunction<0x0C079298, game::camera::turn_limit_near_corner> camera_turn_limit_near_corner{};
inline constexpr GameFunction<0x0C079448, game::camera::turn_along_curve> camera_turn_along_curve{};
inline constexpr GameFunction<0x0C0793E0, game::camera::start_turn> camera_start_turn{};
}  // namespace vs2::game::call
