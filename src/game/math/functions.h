// Functions of src/game/math that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "math/trig.h"

// angle_direction.cpp
namespace vs2::game::math {
void angles_to_direction(uint32_t pitch, uint32_t yaw, float& side, float& up, float& forward);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0906B8, game::math::angles_to_direction> math_sincos_angle{};
}  // namespace vs2::game::call

// angle_fold.cpp
namespace vs2::game::math {
void fold_angle_triplets(uint32_t triplets);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AA456, game::math::fold_angle_triplets> math_fold_angle_triplets{};
}  // namespace vs2::game::call

// angles.cpp
namespace vs2::game::math {
int32_t asin_u16(float x);
int32_t atan_u16(float x);
void offset_point_by_angle(uint32_t object, float& outX, float& outY, float x, float y, float distance);
void polar_offset16(uint32_t angle, float& outA, float& outB, float baseA, float baseB, float radius);
float math_tan_half_angle(uint32_t angle);
int32_t math_read_angle_signed(ContextPointer object, float x, float y);
void vec_rotate2_angle(PointXZ& out, PointXZ& in, uint32_t angle);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C026F40, game::math::asin_u16> math_asin_u16{};
inline constexpr GameFunction<0x0C026FC0, game::math::atan_u16> math_atan_u16{};
inline constexpr GameFunction<0x0C0A46E0, game::math::offset_point_by_angle> math_offset_point_by_angle{};
inline constexpr GameFunction<0x0C0E4EF8, game::math::polar_offset16> math_polar_offset16{};
inline constexpr GameFunction<0x0C0F9320, game::math::math_tan_half_angle> math_tan_half_angle{};
inline constexpr GameFunction<0x0C10996E, game::math::math_read_angle_signed> math_read_angle_signed{};
inline constexpr GameFunction<0x0C109EB0, game::math::vec_rotate2_angle> vec_rotate2_angle{};
}  // namespace vs2::game::call

// bcd.cpp
namespace vs2::game::math {
int32_t math_bcd_to_int(int32_t bcd);
int32_t math_int_to_bcd(int32_t value);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092FD6, game::math::math_bcd_to_int> math_bcd_to_int{};
inline constexpr GameFunction<0x0C09300E, game::math::math_int_to_bcd> math_bcd_time_div_mod{};
}  // namespace vs2::game::call

// current_matrix.cpp
namespace vs2::game::math {
void multiply_current_by(uint32_t matrix);
void multiply_current_paired(uint32_t matrix);
void aim_at_point(uint32_t point, float& outDistance);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0293C0, game::math::multiply_current_by> math_mtx_postmultiply{};
inline constexpr GameFunction<0x0C029460, game::math::multiply_current_paired> math_mtx_multiply_paired{};
inline constexpr GameFunction<0x0C0A9E8A, game::math::aim_at_point> mtx_aim_at_point{};
}  // namespace vs2::game::call

// direction_angles.cpp
namespace vs2::game::math {
void direction_angles(ContextPointer context, uint32_t pair, int32_t& outPitch, int32_t& outHeading, int32_t& outZero);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A384, game::math::direction_angles> math_pos_delta_yaw_pitch{};
}  // namespace vs2::game::call

// intersect.cpp
namespace vs2::game::math {
int32_t point_in_triangle(float px, float py, float ax, float ay, float bx, float by, float cx, float cy);
int32_t math_segment_hit_bool(float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11);
int32_t segment_intersection(float& outX, float& outY, float x1, float y1, float x2, float y2, float x3, float y3,
                             float x4, float y4);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C109AF4, game::math::point_in_triangle> math_point_in_triangle{};
inline constexpr GameFunction<0x0C109D76, game::math::math_segment_hit_bool> math_segment_hit_bool{};
inline constexpr GameFunction<0x0C109D98, game::math::segment_intersection> math_segment_intersection{};
}  // namespace vs2::game::call

// look_matrix.cpp
namespace vs2::game::math {
uint32_t build_head_matrix(ContextPointer context, uint32_t model);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A8E62, game::math::build_head_matrix> model_build_head_matrix{};
}  // namespace vs2::game::call

// math_geom.cpp
namespace vs2::game::math {
int32_t obj_swap_state_block(uint32_t object, uint32_t modeRegister);
int32_t obj_get_cached_pos_3978(uint32_t object, uint32_t& outX, uint32_t& outY, uint32_t& outZ);
int32_t obj_get_cached_pos_39a4(uint32_t object, uint32_t& outX, uint32_t& outY, uint32_t& outZ);
int32_t approach_angle16(int32_t from, int32_t to, int32_t step);
int32_t obj_pair_get_field(uint32_t pair, int32_t key, uint32_t mask);
void project_point_on_line(float& outX, float& outY, float px, float py, float ax, float ay, float bx, float by);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C072CE4, game::math::obj_swap_state_block> obj_swap_state_block{};
inline constexpr GameFunction<0x0C07352E, game::math::obj_get_cached_pos_3978> obj_get_cached_pos_3978{};
inline constexpr GameFunction<0x0C073564, game::math::obj_get_cached_pos_39a4> obj_get_cached_pos_39a4{};
inline constexpr GameFunction<0x0C07A474, game::math::approach_angle16> math_approach_angle16{};
inline constexpr GameFunction<0x0C07A8E8, game::math::obj_pair_get_field> obj_pair_get_field{};
inline constexpr GameFunction<0x0C109E36, game::math::project_point_on_line> math_project_point_on_line{};
}  // namespace vs2::game::call

// normalize.cpp
namespace vs2::game::math {
float normalize_return_length(uint32_t v);
void normalize_in_place(uint32_t v);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02A310, game::math::normalize_return_length> vec3_normalize_in_place_return_length{};
inline constexpr GameFunction<0x0C02A390, game::math::normalize_in_place> vec3_normalize_in_place{};
}  // namespace vs2::game::call

// plane_tests.cpp
namespace vs2::game::math {
uint32_t point_in_view_band(uint32_t heading, ContextPointer context, float targetX, float targetZ, float viewerX,
                            float viewerZ, float near, float far, float side);
uint32_t segments_cross(float ax, float az, float bx, float bz, float cx, float cz, float dx, float dz);
uint32_t point_in_front_band(PointXZ& target, PointXZ& viewer, uint32_t heading, ContextPointer context, float near,
                             float far, float side);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1099AA, game::math::point_in_view_band> math_point_in_view_band{};
inline constexpr GameFunction<0x0C109C4A, game::math::segments_cross> math_segments_cross{};
inline constexpr GameFunction<0x0C109F36, game::math::point_in_front_band> math_point_in_front_band{};
}  // namespace vs2::game::call

// pose_cell_store.cpp
namespace vs2::game::math {
void pose_cell_store(uint32_t player_slot, uint8_t& out);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A471E, game::math::pose_cell_store> pose_cell_store{};
}  // namespace vs2::game::call

// ratio_blend.cpp
namespace vs2::game::math {
uint32_t lerp_u16_by_ratio(int32_t a, int32_t b, float total, float part);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F7D22, game::math::lerp_u16_by_ratio> util_lerp_u16_by_ratio{};
}  // namespace vs2::game::call

// record_vectors.cpp
namespace vs2::game::math {
void vec_copy_xyz_0x30(uint32_t record, float& outX, float& outY, float& outZ);
void vec_add2(uint32_t out, uint32_t a, uint32_t b);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C109950, game::math::vec_copy_xyz_0x30> vec_copy_xyz_0x30{};
inline constexpr GameFunction<0x0C109E9C, game::math::vec_add2> vec_add2{};
}  // namespace vs2::game::call

// scalar_utils.cpp
namespace vs2::game::math {
int32_t is_nan(float value);
float clamp_offset_float(float target, float value, float limit);
int32_t sum_series(int32_t count, int32_t step);
int32_t argmin_float(uint32_t array, int32_t count);
int32_t argmin(const float* values, int32_t count);
float lerp_frac16(int32_t fraction, float from, float to);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C072CC0, game::math::is_nan> math_is_nan{};
inline constexpr GameFunction<0x0C07A452, game::math::clamp_offset_float> math_clamp_offset_float{};
inline constexpr GameFunction<0x0C0DA2FA, game::math::sum_series> math_sum_series{};
inline constexpr GameFunction<0x0C109F00, game::math::argmin_float> math_argmin_float{};
inline constexpr GameFunction<0x0C10A02A, game::math::lerp_frac16> math_lerp_frac16{};
}  // namespace vs2::game::call

// trig.cpp
namespace vs2::game::math {
float cos(BinaryAngle angle);
float sin(BinaryAngle angle);
float tan(BinaryAngle angle);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C027130, game::math::cos> math_cos_u16{};
inline constexpr GameFunction<0x0C0276B0, game::math::sin> math_sin_u16{};
inline constexpr GameFunction<0x0C027970, game::math::tan> math_tan_u16{};
}  // namespace vs2::game::call

// vector.cpp
namespace vs2::game::math {
float inverse_sqrt(float x);
float scale_to_length(uint32_t out, uint32_t v, float newLength);
}  // namespace vs2::game::math
namespace vs2::game::call {
inline constexpr GameFunction<0x0C027360, game::math::inverse_sqrt> math_inv_sqrt{};
inline constexpr GameFunction<0x0C02A100, game::math::scale_to_length> vec_scale_to_len{};
}  // namespace vs2::game::call

// trig.cpp (declared in math/trig.h)
namespace vs2::game::call {
// The direction routine: the binary angle of the vector (a, b), in 1/65536 turn. The original calls it through the
// first word of the match context, which game_main_loop sets once. Callers cut it to 16 bits as the originals do.
inline constexpr GameFunction<0x0C05ABE0, game::math::atan2> math_atan2_fixed{};
}  // namespace vs2::game::call
