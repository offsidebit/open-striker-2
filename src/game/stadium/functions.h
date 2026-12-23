// Functions of src/game/stadium that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// board.cpp
namespace vs2::game::stadium {
void show_board(uint32_t /*unused*/, uint32_t board, uint32_t choice, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD0C8, game::stadium::show_board> stadium_show_board{};
}  // namespace vs2::game::call

// board_model.cpp
namespace vs2::game::stadium {
void draw_scrolled_model(uint32_t board, uint32_t model, uint32_t reversed, uint32_t offset);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FCD9C, game::stadium::draw_scrolled_model> stadium_board_draw_scrolled_model{};
}  // namespace vs2::game::call

// board_numbers.cpp
namespace vs2::game::stadium {
void draw_board_numbers_a(ContextPointer context);
void draw_board_timer_numbers(ContextPointer context);
void draw_board_numbers_b(ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FAF06, game::stadium::draw_board_numbers_a> stadium_board_draw_numbers_models_25540{};
inline constexpr GameFunction<0x0C0FB700, game::stadium::draw_board_timer_numbers> stadium_board_draw_timer_numbers{};
inline constexpr GameFunction<0x0C0FBAE0, game::stadium::draw_board_numbers_b> stadium_board_draw_numbers_models_25635{};
}  // namespace vs2::game::call

// corner_flag.cpp
namespace vs2::game::stadium {
void corner_flag_bounce(ContextPointer context, uint32_t objectAddress, float poleX, float poleZ);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C074C94, game::stadium::corner_flag_bounce> stadium_corner_flag_bounce{};
}  // namespace vs2::game::call

// frame_update.cpp
namespace vs2::game::stadium {
void frame_update(ContextPointer context, uint32_t stadium);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD46C, game::stadium::frame_update> stadium_frame_update{};
}  // namespace vs2::game::call

// goals.cpp
namespace vs2::game::stadium {
void draw_goals_if_visible(ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F96A0, game::stadium::draw_goals_if_visible> stadium_draw_goals_if_visible{};
}  // namespace vs2::game::call

// line_segments.cpp
namespace vs2::game::stadium {
void draw_line_segments();
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F9E36, game::stadium::draw_line_segments> stadium_draw_line_segments{};
}  // namespace vs2::game::call

// marker_lines.cpp
namespace vs2::game::stadium {
void draw_section_marker_lines(ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F9EAC, game::stadium::draw_section_marker_lines> stadium_draw_section_marker_lines{};
}  // namespace vs2::game::call

// object_models.cpp
namespace vs2::game::stadium {
void draw_object_models(uint32_t object, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F99DA, game::stadium::draw_object_models> stadium_draw_object_models{};
}  // namespace vs2::game::call

// object_motion.cpp
namespace vs2::game::stadium {
void stadium_object_restart(uint32_t object, uint32_t period);
void stadium_object_step(uint32_t object, float amplitude, ContextPointer context);
void stadium_object_update(uint32_t object, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C091C94, game::stadium::stadium_object_restart> stadium_object_restart{};
inline constexpr GameFunction<0x0C091CF8, game::stadium::stadium_object_step> stadium_object_step{};
inline constexpr GameFunction<0x0C091D94, game::stadium::stadium_object_update> stadium_object_update{};
}  // namespace vs2::game::call

// object_trios.cpp
namespace vs2::game::stadium {
void draw_section_kind0(uint32_t section);
void draw_section_kind0_upper(uint32_t section);
void draw_section_kind1(uint32_t section);
void draw_section_kind2(uint32_t section);
void draw_section_kind2_middle(uint32_t section);
void draw_section_kind2_upper(uint32_t section);
void draw_section_kind3(uint32_t section);
void draw_trio_models(uint32_t section, uint32_t models);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FA518, game::stadium::draw_section_kind0> stadium_draw_section_kind0{};
inline constexpr GameFunction<0x0C0FA5C2, game::stadium::draw_section_kind0_upper> stadium_draw_section_kind0_upper{};
inline constexpr GameFunction<0x0C0FAE80, game::stadium::draw_section_kind1> stadium_draw_section_kind1{};
inline constexpr GameFunction<0x0C0FB554, game::stadium::draw_section_kind2> stadium_draw_section_kind2{};
inline constexpr GameFunction<0x0C0FB5DA, game::stadium::draw_section_kind2_middle> stadium_draw_section_kind2_middle{};
inline constexpr GameFunction<0x0C0FB662, game::stadium::draw_section_kind2_upper> stadium_draw_section_kind2_upper{};
inline constexpr GameFunction<0x0C0FBA04, game::stadium::draw_section_kind3> stadium_draw_section_kind3{};
inline constexpr GameFunction<0x0C0FCDF4, game::stadium::draw_trio_models> stadium_draw_object_trio_param{};
}  // namespace vs2::game::call

// scrolling_boards.cpp
namespace vs2::game::stadium {
void scroll_board_textures(uint32_t object);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FBE5E, game::stadium::scroll_board_textures> stadium_scroll_board_textures{};
}  // namespace vs2::game::call

// section_models_scaled.cpp
namespace vs2::game::stadium {
void draw_group_models_scaled(uint32_t group, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD060, game::stadium::draw_group_models_scaled> hud_draw_slot_banner{};
}  // namespace vs2::game::call

// section_visibility.cpp
namespace vs2::game::stadium {
int32_t section_visible(ContextPointer context, uint32_t spheres, uint32_t view, float tanHalfAngle, float focal);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F9336, game::stadium::section_visible> stadium_section_visible{};
}  // namespace vs2::game::call

// stadium_frame.cpp
namespace vs2::game::stadium {
void frame_dispatch(ContextPointer context, uint32_t stadium, uint32_t full);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD132, game::stadium::frame_dispatch> stadium_frame_dispatch{};
}  // namespace vs2::game::call

// stand_pairs.cpp
namespace vs2::game::stadium {
void draw_visible_sections_a(uint32_t object, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F9F68, game::stadium::draw_visible_sections_a> stadium_draw_visible_sections_25862{};
}  // namespace vs2::game::call

// stand_rings.cpp
namespace vs2::game::stadium {
void draw_visible_sections_b(uint32_t object, ContextPointer context);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FAB4C, game::stadium::draw_visible_sections_b> stadium_draw_visible_sections_25610{};
}  // namespace vs2::game::call

// stand_sections.cpp
namespace vs2::game::stadium {
void draw_stand_sections(ContextPointer context, uint32_t object);
void draw_section_row(ContextPointer context, uint32_t object);
void draw_kind_sections(ContextPointer context, uint32_t object);
}  // namespace vs2::game::stadium
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FB028, game::stadium::draw_stand_sections> stadium_draw_stand_sections{};
inline constexpr GameFunction<0x0C0FB88C, game::stadium::draw_section_row> stadium_draw_section_row{};
inline constexpr GameFunction<0x0C0FBBAE, game::stadium::draw_kind_sections> stadium_draw_kind_sections{};
}  // namespace vs2::game::call
