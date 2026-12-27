// Functions of src/game/player/zones that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"

// conditions.cpp
namespace vs2::game::player {
int32_t entry_code_fits_zone(uint32_t player, uint32_t other, ContextPointer context);
int32_t cone_clear_both_sides(uint32_t step, uint32_t value);
int32_t step_side_mismatch(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05C78E, game::player::entry_code_fits_zone> ai_entry_code_fits_zone{};
inline constexpr GameFunction<0x0C0A1E4A, game::player::cone_clear_both_sides> ai_cone_clear_both_sides{};
inline constexpr GameFunction<0x0C0A1EC0, game::player::step_side_mismatch> ai_step_side_mismatch{};
}  // namespace vs2::game::call

// contact.cpp
namespace vs2::game::player {
int32_t player_find_contact_slot(uint32_t record, ContextPointer context);
int32_t player_distance_to_target(uint32_t /*unused*/, uint32_t player, ContextPointer context);
int32_t player_compare_slot_angle(uint32_t record, uint32_t slot, uint32_t index, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1025B4, game::player::player_find_contact_slot> player_find_contact_slot{};
inline constexpr GameFunction<0x0C104AEE, game::player::player_distance_to_target> player_distance_to_target{};
inline constexpr GameFunction<0x0C107100, game::player::player_compare_slot_angle> player_compare_slot_angle{};
}  // namespace vs2::game::call

// contact_class.cpp
namespace vs2::game::player {
void player_choose_stance(camera::CameraRecord& cam,ContextPointer context);
int32_t player_classify_contact(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BA7F4, game::player::player_choose_stance> player_choose_stance{};
inline constexpr GameFunction<0x0C0BB166, game::player::player_classify_contact> player_classify_contact{};
}  // namespace vs2::game::call

// distance.cpp
namespace vs2::game::player {
int32_t facing_angle_code(uint32_t playerAddress, int32_t direction);
float distance_to_point(uint32_t player, uint32_t which, float x, float z);
int32_t distance_band(uint32_t player, float distance);
int32_t extent_band(uint32_t player, float distance);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1001FC, game::player::facing_angle_code> player_facing_angle_code{};
inline constexpr GameFunction<0x0C100308, game::player::distance_to_point> player_distance_to_point{};
inline constexpr GameFunction<0x0C1003FC, game::player::distance_band> player_distance_band{};
inline constexpr GameFunction<0x0C100456, game::player::extent_band> player_extent_band{};
}  // namespace vs2::game::call

// follow_check.cpp
namespace vs2::game::player {
int32_t ai_follow_needs_retarget(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A1C54, game::player::ai_follow_needs_retarget> ai_follow_needs_retarget{};
}  // namespace vs2::game::call

// goal_cover.cpp
namespace vs2::game::player {
int32_t defend_target_point(uint32_t record, float& out, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A17C2, game::player::defend_target_point> ai_defend_target_point{};
}  // namespace vs2::game::call

// holder_metric.cpp
namespace vs2::game::player {
float player_owner_distance_value(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DC244, game::player::player_owner_distance_value> player_owner_distance_value{};
}  // namespace vs2::game::call

// neighbours.cpp
namespace vs2::game::player {
void team_collect_neighbour_zones(uint32_t team, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FED10, game::player::team_collect_neighbour_zones> team_collect_neighbour_zones{};
}  // namespace vs2::game::call

// owner_value.cpp
namespace vs2::game::player {
float owner_value(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E45E4, game::player::owner_value> player_owner_value{};
}  // namespace vs2::game::call

// pair_crossing.cpp
namespace vs2::game::player {
int32_t pair_check_a(uint32_t player, uint32_t other, ContextPointer context);
int32_t pair_check_b(uint32_t player, uint32_t other);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E3968, game::player::pair_check_a> player_pair_check_polar_and_intersection{};
inline constexpr GameFunction<0x0C0E3D12, game::player::pair_check_b> player_pair_check_lerp_and_intersection{};
}  // namespace vs2::game::call

// pair_zone.cpp
namespace vs2::game::player {
int32_t pair_zone_check(uint32_t candidates, uint32_t first, uint32_t second, int32_t entry, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1071F4, game::player::pair_zone_check> ai_pair_zone_check{};
}  // namespace vs2::game::call

// phase_queries.cpp
namespace vs2::game::player {
int32_t player_queue_angle(camera::CameraRecord& cam,ContextPointer context);
float player_slot_mean_extent(uint32_t player, ContextPointer context);
float player_count_offset(uint32_t player);
int32_t player_ball_in_reach_or_wide(uint32_t player, ContextPointer context);
void player_record_phase_value(uint32_t value, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BA760, game::player::player_queue_angle> player_queue_angle{};
inline constexpr GameFunction<0x0C0E50E2, game::player::player_slot_mean_extent> player_slot_mean_extent{};
inline constexpr GameFunction<0x0C0E5108, game::player::player_count_offset> player_count_offset{};
inline constexpr GameFunction<0x0C0F1B24, game::player::player_ball_in_reach_or_wide> player_ball_in_reach_or_wide{};
inline constexpr GameFunction<0x0C113272, game::player::player_record_phase_value> player_record_phase_value{};
}  // namespace vs2::game::call

// point_extend.cpp
namespace vs2::game::player {
void player_polar_point_extended(uint32_t player, uint32_t angle, float& out_x, float& out_z, float base_x,
                                 float base_z, float radius, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E4F38, game::player::player_polar_point_extended> player_polar_point_extended{};
}  // namespace vs2::game::call

// team_zones.cpp
namespace vs2::game::player {
void team_record_band_sample(uint32_t team, ContextPointer context);
void team_select_candidate(uint32_t team, ContextPointer context);
void team_update_target_slot(uint32_t team, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10068C, game::player::team_record_band_sample> team_record_band_sample{};
inline constexpr GameFunction<0x0C100780, game::player::team_select_candidate> team_select_candidate{};
inline constexpr GameFunction<0x0C101014, game::player::team_update_target_slot> team_update_target_slot{};
}  // namespace vs2::game::call

// zones.cpp
namespace vs2::game::player {
void player_anim_frame(uint32_t player);
void player_sample_field_zones(uint32_t player, ContextPointer context);
void player_refresh_slot_ai_mode(uint32_t player);
int32_t player_angle_to_point(uint32_t player, uint32_t which, float x, float z, ContextPointer context);
int32_t player_probe_cell(uint32_t player, uint32_t slot, float x, float z);
int32_t player_combined_zone(uint32_t player, float x, float z);
int32_t player_classify_point(uint32_t player, float x, float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA840, game::player::player_anim_frame> player_anim_frame{};
inline constexpr GameFunction<0x0C0E6524, game::player::player_sample_field_zones> player_sample_field_zones{};
inline constexpr GameFunction<0x0C0E6856, game::player::player_refresh_slot_ai_mode> player_refresh_slot_ai_mode{};
inline constexpr GameFunction<0x0C1002D0, game::player::player_angle_to_point> player_angle_to_point{};
inline constexpr GameFunction<0x0C100360, game::player::player_probe_cell> player_probe_cell{};
inline constexpr GameFunction<0x0C1004C0, game::player::player_combined_zone> player_combined_zone{};
inline constexpr GameFunction<0x0C100564, game::player::player_classify_point> player_classify_point{};
}  // namespace vs2::game::call
