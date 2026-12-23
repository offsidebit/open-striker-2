// Functions of src/game/camera that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// camera.cpp
namespace vs2::game::camera {
void basis_update();
int32_t outside_zone(float x, float y);
void pick_parameter(uint32_t recordAddress);
int32_t state_limit(uint32_t recordAddress);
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
void smooth_follow(ContextPointer context, uint32_t subjectAddress, float dead_zone);
void update_target_pose(ContextPointer context, uint32_t subjectAddress);
void follow_ball(ContextPointer context, uint32_t record);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079968, game::camera::smooth_follow> camera_smooth_follow{};
inline constexpr GameFunction<0x0C0BA0EC, game::camera::update_target_pose> camera_pick_follow_target{};
inline constexpr GameFunction<0x0C0D2000, game::camera::follow_ball> ball_follower_update{};
}  // namespace vs2::game::call

// follow_player_target.cpp
namespace vs2::game::camera {
void replay_adjust_toward_player(uint32_t offset, ContextPointer context);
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
float update_pitch(uint32_t targetAddress);
int32_t goal_mouth_off_screen(ContextPointer context, uint32_t targetAddress);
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
float project_point(uint32_t view, uint32_t outScreenX, uint32_t outScreenY, float x, float y, float z,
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
float place_camera_toward(uint32_t camera, float x, float y, float z, float distance);
void replay_shot_step(uint32_t camera, ContextPointer context);
}  // namespace vs2::game::camera
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D33E0, game::camera::place_camera_toward> camera_replay_place_toward{};
inline constexpr GameFunction<0x0C0D3480, game::camera::replay_shot_step> camera_replay_shot_step{};
}  // namespace vs2::game::call

// target_classify.cpp
namespace vs2::game::camera {
void classify_target(uint32_t subject, ContextPointer context);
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
