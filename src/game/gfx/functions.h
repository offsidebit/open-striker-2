// Functions of src/game/gfx that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "math/vector.h"
#include "abi.h"
#include "gfx/sprite_info.h"

// anim_pose.cpp
namespace vs2::game::gfx {
// An end of a line on its way to the screen: x and y, the depth in z (its reciprocal once emitted) and w.
struct LinePoint {
    float x, y, z, w;
};
// The four corners of a piece of a line, in strip order.
struct LineQuad {
    math::Vec3 corner[4];
};
void anim_evaluate_pose(uint32_t model, uint32_t time, uint32_t out, int32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A8876, game::gfx::anim_evaluate_pose> anim_evaluate_pose{};
}  // namespace vs2::game::call

// anim_slot_gather.cpp
namespace vs2::game::gfx {
void anim_slot_gather_points(uint32_t slot);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CB150, game::gfx::anim_slot_gather_points> anim_slot_gather_points{};
}  // namespace vs2::game::call

// anim_slots.cpp
namespace vs2::game::gfx {
void anim_slot_start(uint32_t slot, uint32_t kind);
void anim_slot_reset_points(uint32_t slot);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CB000, game::gfx::anim_slot_start> anim_slot_start{};
inline constexpr GameFunction<0x0C0CB01E, game::gfx::anim_slot_reset_points> anim_slot_reset_points{};
}  // namespace vs2::game::call

// asset_handles.cpp
namespace vs2::game::gfx {
void asset_release_scene_handles();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A85F0, game::gfx::asset_release_scene_handles> asset_release_scene_handles{};
}  // namespace vs2::game::call

// asset_sprite_clipped.cpp
namespace vs2::game::gfx {
void draw_asset_clipped(uint32_t asset, float x, float y, float depth, float alpha);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED414, game::gfx::draw_asset_clipped> gfx_draw_asset_clipped{};
}  // namespace vs2::game::call

// background_plane.cpp
namespace vs2::game::gfx {
void gfx_set_two_bit_mode_word_1_maps_to_0(uint32_t mode);
void gfx_set_background_plane_with_corner_colours(uint32_t topLeft, uint32_t topRight, uint32_t bottomLeft, float w);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C026130, game::gfx::gfx_set_two_bit_mode_word_1_maps_to_0> gfx_set_two_bit_mode_word_1_maps_to_0{};
inline constexpr GameFunction<0x0C026C10, game::gfx::gfx_set_background_plane_with_corner_colours> gfx_set_background_plane_with_corner_colours{};
}  // namespace vs2::game::call

// bitmap_blit.cpp
namespace vs2::game::gfx {
void put_string_block(uint32_t offset, uint32_t screen, uint32_t leftArgument, uint32_t topArgument, uint8_t right,
                      uint8_t bottom, int32_t screenX, int32_t screenY, int8_t litOnly);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10CA8C, game::gfx::put_string_block> text_put_string_block{};
}  // namespace vs2::game::call

// bitmap_expand.cpp
namespace vs2::game::gfx {
void bitmap_expand_rows(uint32_t offset, uint32_t destination);
// The same into a 48 x 32 picture held in C++, a byte per pixel.
struct VmuPicture {
    static constexpr uint32_t kRowBytes = 48, kBytes = 48 * 32;
    uint8_t pixel[kBytes];
};
void expand_bitmap(uint32_t offset, VmuPicture& picture);
void bitmap_mirror_rows(uint32_t image);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10C554, game::gfx::bitmap_expand_rows> bitmap_expand_rows{};
inline constexpr GameFunction<0x0C10C6FC, game::gfx::bitmap_mirror_rows> bitmap_mirror_rows{};
}  // namespace vs2::game::call

// bitmap_text.cpp
namespace vs2::game::gfx {
void bitmap_draw_text(uint32_t buffer, uint32_t text, uint32_t x, uint32_t y, uint8_t second_page);
void bitmap_threshold_rect(uint32_t buffer, uint32_t x0, uint32_t y0, uint32_t x1, uint8_t y1);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10C5BA, game::gfx::bitmap_draw_text> bitmap_draw_text{};
inline constexpr GameFunction<0x0C10C890, game::gfx::bitmap_threshold_rect> bitmap_threshold_rect{};
}  // namespace vs2::game::call

// cell_grid.cpp
namespace vs2::game::gfx {
void cell_grid_apply_block_mode(uint32_t grid, uint32_t leftArgument, uint32_t topArgument, uint32_t rightArgument,
                                uint8_t bottom, uint8_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10C932, game::gfx::cell_grid_apply_block_mode> cell_grid_apply_block_mode{};
}  // namespace vs2::game::call

// debug_text.cpp
namespace vs2::game::gfx {
uint32_t gfx_submit_glyph(uint32_t x, uint32_t y, uint32_t code, uint32_t queue);
uint32_t gfx_print_text(uint32_t text);
void gfx_text_locate(uint32_t column, uint32_t row);
uint32_t gfx_debug_printf(PrintfWords text);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C027CB0, game::gfx::gfx_submit_glyph> gfx_submit_sprite_quad_to_store_queue{};
inline constexpr GameFunction<0x0C027E50, game::gfx::gfx_print_text> gfx_setup_store_queue_and_submit_sprite_header{};
inline constexpr GameFunction<0x0C027FB0, game::gfx::gfx_text_locate> gfx_update_viewport_from_window{};
inline constexpr GameFunction<0x0C028050, game::gfx::gfx_debug_printf> gfx_fetch_state_block_and_apply_registers{};
}  // namespace vs2::game::call

// display_config.cpp
namespace vs2::game::gfx {
int32_t gfx_apply_display_config(uint32_t displayModeDefault, int32_t format, uint32_t ditherDefault,
                                 uint32_t antiAliasDefault);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04A21C, game::gfx::gfx_apply_display_config> gfx_apply_display_config{};
}  // namespace vs2::game::call

// display_mode.cpp
namespace vs2::game::gfx {
int32_t pvr_build_display_params(uint32_t width, int32_t lines, uint32_t format, uint32_t scan, uint32_t formatWord,
                                 uint32_t sixthArgument);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C059B20, game::gfx::pvr_build_display_params> pvr_build_display_params{};
}  // namespace vs2::game::call

// display_mode_init.cpp
namespace vs2::game::gfx {
uint32_t init_display_mode(uint32_t mode, uint32_t flags, uint32_t tileCount);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025F80, game::gfx::init_display_mode> gfx_init_mode{};
}  // namespace vs2::game::call

// display_output_flags.cpp
namespace vs2::game::gfx {
int32_t set_display_output(uint32_t first, uint32_t second);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04B5C8, game::gfx::set_display_output> gfx_store_pair_or_global{};
}  // namespace vs2::game::call

// display_setup.cpp
namespace vs2::game::gfx {
void gfx_set_clear_color(uint32_t rgb);
void gfx_forward_reset(uint32_t first);
void gfx_set_latency_default();
void gfx_set_latency_mode(uint32_t mode);
void gfx_set_pvr_uncached_address(uint32_t address);
void gfx_viewport_setup(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth);
void gfx_set_fn_pair(uint32_t selector);
void gfx_use_second_modifier();
void gfx_configure_render_hook(uint32_t first, uint32_t second);
void gfx_init_tables();
void gfx_init_regs();
uint32_t gfx_float_pack(float density);
void gfx_init_modes(uint32_t argument);
void ta_config_pvr_regs();
int32_t gfx_init_kamui_mode(int32_t mode);
void ta_set_frame_geometry(ContextPointer saved, uint32_t format, uint32_t custom, uint32_t height);
int32_t pvr_set_reg_0x78(float value);
int32_t pvr_set_reg_0x74_sign(int32_t value);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C026020, game::gfx::gfx_set_clear_color> gfx_set_clear_color{};
inline constexpr GameFunction<0x0C0261E0, game::gfx::gfx_forward_reset> gfx_forward_reset{};
inline constexpr GameFunction<0x0C026330, game::gfx::gfx_set_latency_default> gfx_set_latency_default{};
inline constexpr GameFunction<0x0C0263F0, game::gfx::gfx_set_latency_mode> gfx_set_latency_mode{};
inline constexpr GameFunction<0x0C0264C0, game::gfx::gfx_set_pvr_uncached_address> gfx_set_pvr_uncached_address{};
inline constexpr GameFunction<0x0C0266A0, game::gfx::gfx_viewport_setup> gfx_viewport_setup{};
inline constexpr GameFunction<0x0C026B80, game::gfx::gfx_set_fn_pair> gfx_set_fn_pair{};
inline constexpr GameFunction<0x0C026BA0, game::gfx::gfx_use_second_modifier> gfx_use_second_modifier{};
inline constexpr GameFunction<0x0C026BF0, game::gfx::gfx_configure_render_hook> gfx_configure_render_hook{};
inline constexpr GameFunction<0x0C027AE0, game::gfx::gfx_init_tables> gfx_init_tables{};
inline constexpr GameFunction<0x0C027C80, game::gfx::gfx_init_regs> gfx_init_regs{};
inline constexpr GameFunction<0x0C028160, game::gfx::gfx_float_pack> gfx_float_pack{};
inline constexpr GameFunction<0x0C02BD50, game::gfx::gfx_init_modes> gfx_init_modes{};
inline constexpr GameFunction<0x0C04A120, game::gfx::ta_config_pvr_regs> ta_config_pvr_regs{};
inline constexpr GameFunction<0x0C04A18C, game::gfx::gfx_init_kamui_mode> gfx_init_kamui_mode{};
inline constexpr GameFunction<0x0C04AB40, game::gfx::ta_set_frame_geometry> ta_set_frame_geometry{};
inline constexpr GameFunction<0x0C04AD3A, game::gfx::pvr_set_reg_0x78> pvr_set_reg_0x78{};
inline constexpr GameFunction<0x0C04F71C, game::gfx::pvr_set_reg_0x74_sign> pvr_set_reg_0x74_sign{};
}  // namespace vs2::game::call

// display_shadows.cpp
namespace vs2::game::gfx {
// The display parameter block (display_shadows.cpp names its words).
struct DisplayParameters {
    uint32_t words[29];
};
void display_params_to_shadows(DisplayParameters parameters);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C059980, game::gfx::display_params_to_shadows> pvr_display_params_to_shadows{};
}  // namespace vs2::game::call

// draw_misc.cpp
namespace vs2::game::gfx {
int32_t ta_check_idle(uint32_t slot);
void pal_flush();
void gfx_flush_frame();
void gfx_store_entry(uint32_t index, float first, float second, float third);
void gfx_mtx_copy16(uint32_t destination, uint32_t source);
void gfx_draw_lines_default();
void gfx_mtx_translate_neg(uint32_t vector);
void gfx_compose_view_matrices();
int32_t gfx_clip_line_near(LinePoint& a, LinePoint& b);
void ta_write_strip_vertex(uint32_t destination, LineQuad& corners, uint32_t& value);
void ta_emit_line_seg_whole(uint32_t destination, math::Vec3& p, math::Vec3& q, uint32_t& value, float a, float b);
void ta_emit_line_seg_last_piece(uint32_t destination, math::Vec3& p, math::Vec3& q, uint32_t& value, float a, float b);
void ta_emit_line_seg_middle_piece(uint32_t destination, math::Vec3& p, math::Vec3& q, uint32_t& value, float a,
                                   float b);
void ta_emit_line_seg_first_piece(uint32_t destination, math::Vec3& p, math::Vec3& q, uint32_t& value, float a,
                                  float b);
void effect_fade_slot(uint32_t owner, int32_t index);
void effect_draw_model(uint32_t effect);
void gfx_set_slot_position(uint32_t index, int32_t x, int32_t y);
void gfx_flush_dirty_state_and_scale();
void gfx_flush_dirty_state();
void gfx_set_color_u8x3(int32_t red, int32_t green, int32_t blue);
uint32_t sprite_layer_get_checked(int32_t index);
float sprite_layer_get_scale(int32_t index);
void sprite_layer_set_field2(int32_t index, uint32_t value);
void sprite_layer_set_flag0(int32_t index, int32_t enable);
void sprite_layer_set_position(int32_t index, int32_t first, int32_t second, int32_t third);
void sprite_layer_clear_flag0_all(int32_t index);
void sprite_layer_draw_all();
void sprite_layer_clear_flags_all();
void sprite_layer_set_offset(int32_t index, float x, float y);
void sprite_layer_set_handler(int32_t index, uint32_t value);
void sprite_layer_clear_flag4(int32_t index);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023004, game::gfx::ta_check_idle> ta_check_idle{};
inline constexpr GameFunction<0x0C025880, game::gfx::pal_flush> pal_flush{};
inline constexpr GameFunction<0x0C025980, game::gfx::gfx_flush_frame> gfx_flush_frame{};
inline constexpr GameFunction<0x0C028200, game::gfx::gfx_store_entry> gfx_store_entry{};
inline constexpr GameFunction<0x0C028810, game::gfx::gfx_mtx_copy16> gfx_mtx_copy16{};
inline constexpr GameFunction<0x0C0294E0, game::gfx::gfx_draw_lines_default> gfx_draw_lines_default{};
inline constexpr GameFunction<0x0C029F40, game::gfx::gfx_mtx_translate_neg> gfx_mtx_translate_neg{};
inline constexpr GameFunction<0x0C02B490, game::gfx::gfx_compose_view_matrices> gfx_compose_view_matrices{};
inline constexpr GameFunction<0x0C02DA80, game::gfx::gfx_clip_line_near> gfx_clip_line_near{};
inline constexpr GameFunction<0x0C02DAF0, game::gfx::ta_write_strip_vertex> ta_write_strip_vertex{};
inline constexpr GameFunction<0x0C02DB70, game::gfx::ta_emit_line_seg_whole> ta_emit_line_seg_whole{};
inline constexpr GameFunction<0x0C02DC00, game::gfx::ta_emit_line_seg_last_piece> ta_emit_line_seg_last_piece{};
inline constexpr GameFunction<0x0C02DC80, game::gfx::ta_emit_line_seg_middle_piece> ta_emit_line_seg_middle_piece{};
inline constexpr GameFunction<0x0C02DD00, game::gfx::ta_emit_line_seg_first_piece> ta_emit_line_seg_first_piece{};
inline constexpr GameFunction<0x0C0CB164, game::gfx::effect_fade_slot> effect_fade_slot{};
inline constexpr GameFunction<0x0C0CBB1A, game::gfx::effect_draw_model> effect_draw_model{};
inline constexpr GameFunction<0x0C0EC1DC, game::gfx::gfx_set_slot_position> gfx_set_slot_position{};
inline constexpr GameFunction<0x0C1144D6, game::gfx::gfx_flush_dirty_state_and_scale> gfx_flush_dirty_state_and_scale{};
inline constexpr GameFunction<0x0C114502, game::gfx::gfx_flush_dirty_state> gfx_flush_dirty_state{};
inline constexpr GameFunction<0x0C114DA6, game::gfx::gfx_set_color_u8x3> gfx_set_color_u8x3{};
inline constexpr GameFunction<0x0C1225DC, game::gfx::sprite_layer_get_checked> sprite_layer_get_checked{};
inline constexpr GameFunction<0x0C122638, game::gfx::sprite_layer_get_scale> sprite_layer_get_scale{};
inline constexpr GameFunction<0x0C12269E, game::gfx::sprite_layer_set_field2> sprite_layer_set_field2{};
inline constexpr GameFunction<0x0C1226C0, game::gfx::sprite_layer_set_flag0> sprite_layer_set_flag0{};
inline constexpr GameFunction<0x0C1226E8, game::gfx::sprite_layer_set_position> sprite_layer_set_position{};
inline constexpr GameFunction<0x0C122C3C, game::gfx::sprite_layer_clear_flag0_all> sprite_layer_clear_flag0_all{};
inline constexpr GameFunction<0x0C122C7E, game::gfx::sprite_layer_draw_all> sprite_layer_draw_all{};
inline constexpr GameFunction<0x0C122CC0, game::gfx::sprite_layer_clear_flags_all> sprite_layer_clear_flags_all{};
inline constexpr GameFunction<0x0C122DDE, game::gfx::sprite_layer_set_offset> sprite_layer_set_offset{};
inline constexpr GameFunction<0x0C122ED0, game::gfx::sprite_layer_set_handler> sprite_layer_set_handler{};
inline constexpr GameFunction<0x0C122F0A, game::gfx::sprite_layer_clear_flag4> sprite_layer_clear_flag4{};
}  // namespace vs2::game::call

// effect_entry_spread.cpp
namespace vs2::game::gfx {
void effect_entry_spread(uint32_t entry, int32_t index);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C090E94, game::gfx::effect_entry_spread> effect_entry_spread{};
}  // namespace vs2::game::call

// effect_frame.cpp
namespace vs2::game::gfx {
void effect_table_frame_step(ContextPointer context);
void effect_frame_draw_all(ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C091AEC, game::gfx::effect_table_frame_step> effect_table_frame_step{};
inline constexpr GameFunction<0x0C0929E4, game::gfx::effect_frame_draw_all> effect_frame_draw_all{};
}  // namespace vs2::game::call

// effect_loose_piece.cpp
namespace vs2::game::gfx {
void effect_loose_piece_step(uint32_t piece, float ballX, float ballY, float ballZ, float otherX, float otherZ);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C090F90, game::gfx::effect_loose_piece_step> effect_loose_piece_step{};
}  // namespace vs2::game::call

// effect_records.cpp
namespace vs2::game::gfx {
void effect_record_init();
int32_t effect_record_reset(uint32_t record);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CBE74, game::gfx::effect_record_init> effect_record_init{};
inline constexpr GameFunction<0x0C0CBE90, game::gfx::effect_record_reset> effect_record_reset{};
}  // namespace vs2::game::call

// effect_slots.cpp
namespace vs2::game::gfx {
void effect_slot_init_record(uint32_t record, uint32_t index);
void effect_setup_slot_from_table(uint32_t record, int32_t index, ContextPointer context);
void effect_slot_draw_animated(uint32_t record);
void effect_draw_particle_pool();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092AD2, game::gfx::effect_slot_init_record> effect_slot_init_record{};
inline constexpr GameFunction<0x0C092B64, game::gfx::effect_setup_slot_from_table> effect_setup_slot_from_table{};
inline constexpr GameFunction<0x0C092E9C, game::gfx::effect_slot_draw_animated> effect_slot_draw_animated{};
inline constexpr GameFunction<0x0C0959C8, game::gfx::effect_draw_particle_pool> effect_draw_particle_pool{};
}  // namespace vs2::game::call

// effect_table_draw.cpp
namespace vs2::game::gfx {
void effect_draw_static(uint32_t index, uint32_t section, float x, float y, float z, ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092914, game::gfx::effect_draw_static> effect_frame_draw_unit{};
}  // namespace vs2::game::call

// entry_table.cpp
namespace vs2::game::gfx {
int32_t entry_table_reset(uint32_t index_pointer);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0435FC, game::gfx::entry_table_reset> entry_table_reset{};
}  // namespace vs2::game::call

// fog_table.cpp
namespace vs2::game::gfx {
void update_fog_table();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C114C50, game::gfx::update_fog_table> gfx_update_fog_table{};
}  // namespace vs2::game::call

// frame_buffer_alloc.cpp
namespace vs2::game::gfx {
int32_t ta_alloc_frame_buffer(uint32_t surface, uint32_t second, uint32_t height, uint32_t custom, uint32_t clear);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04A960, game::gfx::ta_alloc_frame_buffer> ta_alloc_frame_buffer{};
}  // namespace vs2::game::call

// frame_buffer_free.cpp
namespace vs2::game::gfx {
uint32_t gfx_forward_global_strip_context_to_submit();
uint32_t gfx_free_frame_buffers();
uint32_t kmiFBfreeEx(uint32_t first, uint32_t second);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C026C00, game::gfx::gfx_forward_global_strip_context_to_submit> gfx_forward_global_strip_context_to_submit{};
inline constexpr GameFunction<0x0C050392, game::gfx::gfx_free_frame_buffers> gfx_kmi_fb_free_if_set{};
inline constexpr GameFunction<0x0C0553C0, game::gfx::kmiFBfreeEx> kmiFBfreeEx{};
}  // namespace vs2::game::call

// frame_flip.cpp
namespace vs2::game::gfx {
uint32_t pvr_flip_wait();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04BBE0, game::gfx::pvr_flip_wait> pvr_flip_wait{};
}  // namespace vs2::game::call

// gfx_state.cpp
namespace vs2::game::gfx {
void gfx_setup_ctx_block(uint32_t param);
void gfx_set_ctx_ptr(uint32_t pointer);
void gfx_set_table_ptr(uint32_t pointer);
void gfx_set_flag_ctrl(uint32_t control);
void gfx_pack_control_word();
void gfx_enable_flag_1();
void gfx_set_pair(uint32_t first, uint32_t second);
void gfx_set_multi_record_mode_word(uint32_t value);
void gfx_set_entry_flag(uint32_t entry, uint32_t value);
// The word before the colour channels is the luma once gfx_set_color_luma has stored it.
struct ColourVector {
    float luma, red, green, blue;
};
void gfx_set_color_luma(ColourVector& colour);
void gfx_store_vec4(uint32_t entry, ColourVector& vector);
void gfx_set_slot_mask(int32_t entry, uint32_t value);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0262B0, game::gfx::gfx_setup_ctx_block> gfx_setup_ctx_block{};
inline constexpr GameFunction<0x0C026320, game::gfx::gfx_set_ctx_ptr> gfx_set_ctx_ptr{};
inline constexpr GameFunction<0x0C027AA0, game::gfx::gfx_set_table_ptr> gfx_set_table_ptr{};
inline constexpr GameFunction<0x0C027B80, game::gfx::gfx_set_flag_ctrl> gfx_set_flag_ctrl{};
inline constexpr GameFunction<0x0C027C30, game::gfx::gfx_pack_control_word> gfx_pack_control_word{};
inline constexpr GameFunction<0x0C027E20, game::gfx::gfx_enable_flag_1> gfx_enable_flag_1{};
inline constexpr GameFunction<0x0C027E40, game::gfx::gfx_set_pair> gfx_set_pair{};
inline constexpr GameFunction<0x0C0281F0, game::gfx::gfx_set_multi_record_mode_word> gfx_set_multi_record_mode_word{};
inline constexpr GameFunction<0x0C028360, game::gfx::gfx_set_entry_flag> gfx_set_entry_flag{};
inline constexpr GameFunction<0x0C028380, game::gfx::gfx_set_color_luma> gfx_set_color_luma{};
inline constexpr GameFunction<0x0C0283D0, game::gfx::gfx_store_vec4> gfx_store_vec4{};
inline constexpr GameFunction<0x0C0284B0, game::gfx::gfx_set_slot_mask> gfx_set_slot_mask{};
}  // namespace vs2::game::call

// gfx_state_init.cpp
namespace vs2::game::gfx {
void gfx_state_init(uint32_t value);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1142D8, game::gfx::gfx_state_init> gfx_state_init{};
}  // namespace vs2::game::call

// gfx_wrappers.cpp
namespace vs2::game::gfx {
int32_t vmu_read_card_info_unless_busy(uint32_t slot, uint32_t argument);
int32_t vmu_find_file_unless_busy(uint32_t slot, uint32_t argument);
void gfx_apply_default_state(uint32_t topLeft, uint32_t topRight, uint32_t bottomLeft);
void gfx_set_reg_0xb0_packed_colour(uint32_t packed);
void gfx_flush_ae38(uint32_t value);
int32_t pvr_set_reg_0xb8(uint32_t value);
void tex_flush_sort_queues();
void tex_upload_block(uint32_t destination, uint32_t source, uint32_t sizeCode);
uint32_t tex_flush_sort_pair();
int32_t pvr_write_reg_thunk(uint32_t offset, uint32_t value);
void effect_send_stub();
void gfx_set_palette_format(uint32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022B7C, game::gfx::vmu_read_card_info_unless_busy> vmu_read_card_info_unless_busy{};
inline constexpr GameFunction<0x0C022FA4, game::gfx::vmu_find_file_unless_busy> vmu_find_file_unless_busy{};
inline constexpr GameFunction<0x0C025C90, game::gfx::gfx_apply_default_state> gfx_apply_default_state{};
inline constexpr GameFunction<0x0C028100, game::gfx::gfx_set_reg_0xb0_packed_colour> gfx_set_reg_0xb0_packed_colour{};
inline constexpr GameFunction<0x0C028140, game::gfx::gfx_flush_ae38> gfx_flush_ae38{};
inline constexpr GameFunction<0x0C04AE38, game::gfx::pvr_set_reg_0xb8> pvr_set_reg_0xb8{};
inline constexpr GameFunction<0x0C04DA94, game::gfx::tex_flush_sort_queues> tex_flush_sort_queues{};
inline constexpr GameFunction<0x0C04E040, game::gfx::tex_upload_block> tex_upload_block{};
inline constexpr GameFunction<0x0C0557EE, game::gfx::tex_flush_sort_pair> tex_flush_sort_pair{};
inline constexpr GameFunction<0x0C0578EC, game::gfx::pvr_write_reg_thunk> pvr_write_reg_thunk{};
inline constexpr GameFunction<0x0C0E056A, game::gfx::effect_send_stub> effect_send_stub{};
inline constexpr GameFunction<0x0C114E72, game::gfx::gfx_set_palette_format> gfx_set_mode{};
}  // namespace vs2::game::call

// global_word_setters.cpp
namespace vs2::game::gfx {
void gfx_set_register_block_head_word(uint32_t value);
uint32_t gfx_store_two_pointers(uint32_t base, uint32_t bytes);
uint32_t gfx_or_global_flags(uint32_t bits);
uint32_t gfx_store_global_pointer(uint32_t value);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028040, game::gfx::gfx_set_register_block_head_word> gfx_set_register_block_head_word{};
inline constexpr GameFunction<0x0C04B440, game::gfx::gfx_store_two_pointers> gfx_store_two_pointers{};
inline constexpr GameFunction<0x0C051480, game::gfx::gfx_or_global_flags> gfx_or_global_flags{};
inline constexpr GameFunction<0x0C051500, game::gfx::gfx_store_global_pointer> gfx_store_global_pointer{};
}  // namespace vs2::game::call

// hardware_config.cpp
namespace vs2::game::gfx {
int32_t gfx_init_hardware_config();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C054BE0, game::gfx::gfx_init_hardware_config> gfx_init_hardware_config{};
}  // namespace vs2::game::call

// light_transforms.cpp
namespace vs2::game::gfx {
void gfx_light_table_transform_entries_to_view_space();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028420, game::gfx::gfx_light_table_transform_entries_to_view_space> gfx_light_table_transform_entries_to_view_space{};
}  // namespace vs2::game::call

// line_draw.cpp
namespace vs2::game::gfx {
uint32_t pack_color_argb(float alpha, float red, float green, float blue);
uint32_t gfx_begin_lines(uint32_t flags);
int32_t gfx_clip_line(LinePoint& start, LinePoint& end);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02D100, game::gfx::pack_color_argb> gfx_pack_color_argb{};
inline constexpr GameFunction<0x0C02D6C0, game::gfx::gfx_begin_lines> gfx_begin_lines{};
inline constexpr GameFunction<0x0C02D990, game::gfx::gfx_clip_line> gfx_clip_line{};
}  // namespace vs2::game::call

// line_emit.cpp
namespace vs2::game::gfx {
uint32_t emit_line(uint32_t queue, LinePoint& start, LinePoint& end, uint32_t& value);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02DE10, game::gfx::emit_line> gfx_emit_line{};
}  // namespace vs2::game::call

// line_list_draw.cpp
namespace vs2::game::gfx {
uint32_t gfx_draw_line_list_mod(uint32_t list);
uint32_t gfx_draw_line_list(uint32_t list, uint32_t flags);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02D3C0, game::gfx::gfx_draw_line_list_mod> gfx_draw_line_list_mod{};
inline constexpr GameFunction<0x0C02D540, game::gfx::gfx_draw_line_list> gfx_draw_line_list{};
}  // namespace vs2::game::call

// line_lists.cpp
namespace vs2::game::gfx {
void gfx_draw_line_list_default(uint32_t list);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02D3A0, game::gfx::gfx_draw_line_list_default> gfx_draw_line_list_default{};
}  // namespace vs2::game::call

// line_single_draw.cpp
namespace vs2::game::gfx {
uint32_t gfx_draw_line(uint32_t start, uint32_t end, uint32_t colour);
void gfx_emit_wide_line_four_vertices(uint32_t destination, LinePoint& point, uint32_t value, float half);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02D360, game::gfx::gfx_draw_line> gfx_draw_line{};
inline constexpr GameFunction<0x0C02DD90, game::gfx::gfx_emit_wide_line_four_vertices> gfx_emit_wide_line_four_vertices{};
}  // namespace vs2::game::call

// matrix.cpp
namespace vs2::game::gfx {
void transform_point(uint32_t v, LinePoint& out);
void transform_direction(uint32_t v, uint32_t out);
void multiply_matrix(uint32_t matrix);
int32_t pop_matrix(int32_t count);
int32_t push_matrix(uint32_t matrix);
void invert_rigid_matrix();
void transpose_matrix();
void translate_matrix(float x, float y, float z);
void translate_matrix_by(uint32_t vec3);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0286F0, game::gfx::transform_point> gfx_mtx_transform_point{};
inline constexpr GameFunction<0x0C028790, game::gfx::transform_direction> gfx_mtx_transform_dir{};
inline constexpr GameFunction<0x0C0294A0, game::gfx::multiply_matrix> gfx_mtx_multiply{};
inline constexpr GameFunction<0x0C029780, game::gfx::pop_matrix> gfx_mtx_pop{};
inline constexpr GameFunction<0x0C0297D0, game::gfx::push_matrix> gfx_mtx_push{};
inline constexpr GameFunction<0x0C029890, game::gfx::invert_rigid_matrix> gfx_mtx_invert_rigid{};
inline constexpr GameFunction<0x0C029F00, game::gfx::transpose_matrix> gfx_mtx_transpose{};
inline constexpr GameFunction<0x0C029F30, game::gfx::translate_matrix> gfx_mtx_translate_xyz{};
inline constexpr GameFunction<0x0C029F60, game::gfx::translate_matrix_by> gfx_mtx_translate{};
}  // namespace vs2::game::call

// matrix_bank.cpp
namespace vs2::game::gfx {
uint32_t gfx_mtx_store_current(uint32_t destination);
uint32_t gfx_mtx_store_current(uint32_t destination);
void gfx_mtx_post_multiply(uint32_t columns);
void gfx_mtx_rotate_x_sincos(float s, float c);
void gfx_mtx_rotate_y_sincos(float s, float c);
void gfx_mtx_load_identity();
void gfx_mtx_load_rotated_neg(uint32_t source);
void gfx_camera_look_at_obj_save(uint32_t object);
void gfx_mtx_load_heading_euler(uint32_t record, uint32_t angles);
void gfx_reset_model_matrix();
uint32_t gfx_save_matrix_pair();
void gfx_reset_model_matrix();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028900, game::gfx::gfx_mtx_store_current> gfx_mtx_store_current{};
inline constexpr GameFunction<0x0C0289F0, game::gfx::gfx_mtx_store_current> gfx_mtx_store_current_xd{};
inline constexpr GameFunction<0x0C029420, game::gfx::gfx_mtx_post_multiply> gfx_mtx_post_multiply{};
inline constexpr GameFunction<0x0C0299D0, game::gfx::gfx_mtx_rotate_x_sincos> gfx_mtx_rotate_x_sincos{};
inline constexpr GameFunction<0x0C029B80, game::gfx::gfx_mtx_rotate_y_sincos> gfx_mtx_rotate_y_sincos{};
inline constexpr GameFunction<0x0C029F80, game::gfx::gfx_mtx_load_identity> gfx_mtx_load_identity{};
inline constexpr GameFunction<0x0C02B450, game::gfx::gfx_mtx_load_rotated_neg> gfx_mtx_load_rotated_neg{};
inline constexpr GameFunction<0x0C076E9C, game::gfx::gfx_camera_look_at_obj_save> gfx_camera_look_at_obj_save{};
inline constexpr GameFunction<0x0C0A9F88, game::gfx::gfx_mtx_load_heading_euler> gfx_mtx_load_heading_euler{};
inline constexpr GameFunction<0x0C11433E, game::gfx::gfx_reset_model_matrix> gfx_reset_model_matrix{};
inline constexpr GameFunction<0x0C1143A6, game::gfx::gfx_save_matrix_pair> gfx_save_matrix_pair{};
inline constexpr GameFunction<0x0C1144D2, game::gfx::gfx_reset_model_matrix> gfx_reset_model_matrix_thunk{};
}  // namespace vs2::game::call

// matrix_load.cpp
namespace vs2::game::gfx {
void gfx_mtx_load_current(uint32_t source);
void gfx_mtx_load_current(uint32_t source);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C029060, game::gfx::gfx_mtx_load_current> gfx_mtx_load_current{};
inline constexpr GameFunction<0x0C0290D0, game::gfx::gfx_mtx_load_current> gfx_mtx_load_current_xd{};
}  // namespace vs2::game::call

// matrix_register_ops.cpp
namespace vs2::game::gfx {
void gfx_mtx_transform_point_xyz(uint32_t point, uint32_t out);
void gfx_mtx_invert_rigid_from_registers();
void gfx_mtx_rotate_z_u16_angle(uint32_t angle);
void gfx_load_model_matrix();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028730, game::gfx::gfx_mtx_transform_point_xyz> gfx_mtx_transform_point_xyz{};
inline constexpr GameFunction<0x0C0288A0, game::gfx::gfx_mtx_invert_rigid_from_registers> gfx_mtx_invert_rigid_from_registers{};
inline constexpr GameFunction<0x0C029C10, game::gfx::gfx_mtx_rotate_z_u16_angle> gfx_mtx_rotate_z_u16_angle{};
inline constexpr GameFunction<0x0C114400, game::gfx::gfx_load_model_matrix> gfx_set_default_float_table{};
}  // namespace vs2::game::call

// matrix_stack_setup.cpp
namespace vs2::game::gfx {
uint32_t gfx_alloc_surface(uint32_t stack, uint32_t buffer, int32_t capacity);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028B10, game::gfx::gfx_alloc_surface> gfx_alloc_surface{};
}  // namespace vs2::game::call

// matrix_stack_slots.cpp
namespace vs2::game::gfx {
uint32_t gfx_init_surfaces(uint32_t buffer, int32_t capacity);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028B50, game::gfx::gfx_init_surfaces> gfx_init_surfaces{};
}  // namespace vs2::game::call

// menu_page.cpp
namespace vs2::game::gfx {
void hud_draw_menu_page(ContextPointer context, uint32_t cells, int32_t index, int32_t limit);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08A0F6, game::gfx::hud_draw_menu_page> hud_draw_menu_page{};
}  // namespace vs2::game::call

// mode_states.cpp
namespace vs2::game::gfx {
void mode_after_handler_push_sound_bytes(ContextPointer context);
uint32_t mode_set_entry_state(ContextPointer context, uint32_t entry, uint32_t state);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0767FA, game::gfx::mode_after_handler_push_sound_bytes> snd_queue_push_record_fields{};
inline constexpr GameFunction<0x0C0E0508, game::gfx::mode_set_entry_state> mode_set_entry_state{};
}  // namespace vs2::game::call

// model_draw.cpp
namespace vs2::game::gfx {
void model_begin_draw(uint32_t entry);
void model_begin_draw_fraction(uint32_t entry, float fraction);
void gfx_draw_submit(uint32_t entry);
void model_draw_index(uint32_t index);
void model_draw_index_unit(uint32_t index);
void model_draw_index_lerp(uint32_t index, float fraction);
void model_draw_index_saved_mtx(uint32_t index);
void model_draw_index_saved_mtx_lerp(uint32_t index, float fraction);
void model_draw_index_fast(uint32_t index);
void model_draw_index_lerp_fast(uint32_t index, float fraction);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02B5C0, game::gfx::model_begin_draw> gfx_draw_setup_int{};
inline constexpr GameFunction<0x0C02B620, game::gfx::model_begin_draw_fraction> gfx_draw_setup_fraction{};
inline constexpr GameFunction<0x0C02BDF0, game::gfx::gfx_draw_submit> gfx_draw_submit{};
inline constexpr GameFunction<0x0C11452E, game::gfx::model_draw_index> model_draw_index{};
inline constexpr GameFunction<0x0C1145A6, game::gfx::model_draw_index_unit> model_draw_index_unit{};
inline constexpr GameFunction<0x0C1145A8, game::gfx::model_draw_index_lerp> model_draw_index_lerp{};
inline constexpr GameFunction<0x0C11462A, game::gfx::model_draw_index_saved_mtx> model_draw_index_saved_mtx{};
inline constexpr GameFunction<0x0C11462C, game::gfx::model_draw_index_saved_mtx_lerp> model_draw_index_saved_mtx_lerp{};
inline constexpr GameFunction<0x0C1146EE, game::gfx::model_draw_index_fast> model_draw_index_fast{};
inline constexpr GameFunction<0x0C1146F0, game::gfx::model_draw_index_lerp_fast> model_draw_index_lerp_fast{};
}  // namespace vs2::game::call

// model_motion.cpp
namespace vs2::game::gfx {
void model_load_mesh_header(uint32_t model);
void model_add_envelope(uint32_t model);
void update_transform_cache(uint32_t object);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A8720, game::gfx::model_load_mesh_header> model_load_mesh_header{};
inline constexpr GameFunction<0x0C0AA6B8, game::gfx::model_add_envelope> model_add_envelope{};
inline constexpr GameFunction<0x0C0AA80A, game::gfx::update_transform_cache> model_update_transform_cache{};
}  // namespace vs2::game::call

// model_part_matrix.cpp
namespace vs2::game::gfx {
uint32_t model_rotate_part_store_basis(uint32_t record);
void model_solve_leg(uint32_t record, int32_t kind);
void model_solve_arm(uint32_t record, int32_t kind);
void model_draw_parts_by_flags(uint32_t record);
void model_place_points_look_at(uint32_t record, ContextPointer context);
void model_part_points_to_view(uint32_t record);
void model_part_mtx_heading_pitch(uint32_t record);
void model_part_mtx_heading(uint32_t record);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A91C4, game::gfx::model_rotate_part_store_basis> model_rotate_part_store_basis{};
inline constexpr GameFunction<0x0C0A92A8, game::gfx::model_solve_leg> model_solve_leg{};
inline constexpr GameFunction<0x0C0A987E, game::gfx::model_solve_arm> model_solve_arm{};
inline constexpr GameFunction<0x0C0AA052, game::gfx::model_draw_parts_by_flags> model_draw_parts_by_flags{};
inline constexpr GameFunction<0x0C0AA9DC, game::gfx::model_place_points_look_at> model_place_points_look_at{};
inline constexpr GameFunction<0x0C0AADB2, game::gfx::model_part_points_to_view> model_part_points_to_view{};
inline constexpr GameFunction<0x0C0AAE9C, game::gfx::model_part_mtx_heading_pitch> model_part_mtx_heading_pitch{};
inline constexpr GameFunction<0x0C0AAFBC, game::gfx::model_part_mtx_heading> model_part_mtx_heading{};
}  // namespace vs2::game::call

// model_part_textures.cpp
namespace vs2::game::gfx {
uint32_t apply_part_texture_attributes(uint32_t model, uint32_t remap, uint32_t useRemap);
uint32_t release_part_textures(uint32_t model, uint32_t remap, uint32_t useRemap);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03B560, game::gfx::apply_part_texture_attributes> tex_apply_default_attr_slot{};
inline constexpr GameFunction<0x0C03B650, game::gfx::release_part_textures> tex_free_slot_index_range{};
}  // namespace vs2::game::call

// model_tree_draw.cpp
namespace vs2::game::gfx {
void model_draw_index_block(uint32_t root, float fraction);
void model_draw_index_unit_tail(uint32_t root);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0459A0, game::gfx::model_draw_index_block> model_draw_index_block{};
inline constexpr GameFunction<0x0C0459E0, game::gfx::model_draw_index_unit_tail> model_draw_index_unit_tail{};
}  // namespace vs2::game::call

// model_vector.cpp
namespace vs2::game::gfx {
void gfx_store_vec3_and_copy(float x, float y, float z);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02B790, game::gfx::gfx_store_vec3_and_copy> gfx_store_vec3_and_copy{};
}  // namespace vs2::game::call

// modifier_volume.cpp
namespace vs2::game::gfx {
void model_emit_modifier_volume(uint32_t model, uint32_t parameters, uint32_t capPoint, uint32_t volumes);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03B860, game::gfx::model_emit_modifier_volume> model_emit_modifier_volume{};
}  // namespace vs2::game::call

// object_motion.cpp
namespace vs2::game::gfx {
void obj_update_motion(ContextPointer context, uint32_t object_address);
void obj_motion_limit_vertical(uint32_t object_address);
void obj_motion_limit_side(ContextPointer context, uint32_t object_address);
void obj_motion_limit_back(ContextPointer context, uint32_t object_address);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07452C, game::gfx::obj_update_motion> obj_update_motion{};
inline constexpr GameFunction<0x0C0746DA, game::gfx::obj_motion_limit_vertical> goal_net_limit_roof{};
inline constexpr GameFunction<0x0C07481E, game::gfx::obj_motion_limit_side> goal_net_limit_side{};
inline constexpr GameFunction<0x0C074A82, game::gfx::obj_motion_limit_back> goal_net_limit_back{};
}  // namespace vs2::game::call

// object_pair.cpp
namespace vs2::game::gfx {
void object_pair_init(ContextPointer object, uint32_t pair, uint32_t first, uint32_t second);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A86A, game::gfx::object_pair_init> object_pair_init{};
}  // namespace vs2::game::call

// object_reset.cpp
namespace vs2::game::gfx {
void obj_reset_keep_header(uint32_t record);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DA320, game::gfx::obj_reset_keep_header> obj_reset_keep_header{};
}  // namespace vs2::game::call

// option_rows.cpp
namespace vs2::game::gfx {
void hud_draw_option_rows();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10DC08, game::gfx::hud_draw_option_rows> hud_draw_option_rows{};
}  // namespace vs2::game::call

// palette_load.cpp
namespace vs2::game::gfx {
int32_t pal_copy_entries(uint32_t first, uint32_t source, uint32_t count);
int32_t pal_load_entries_clamped(uint32_t first, uint32_t source, int32_t count);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028670, game::gfx::pal_copy_entries> pal_copy_entries{};
inline constexpr GameFunction<0x0C114E7A, game::gfx::pal_load_entries_clamped> pal_load_entries_clamped{};
}  // namespace vs2::game::call

// palette_mode.cpp
namespace vs2::game::gfx {
uint32_t pal_set_mode_from_table(uint32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0258B0, game::gfx::pal_set_mode_from_table> pal_set_mode_from_table{};
}  // namespace vs2::game::call

// player_marker_models.cpp
namespace vs2::game::gfx {
void model_draw_player_unit_ctx_compact(uint32_t player, float scaleX, float scaleY);
void model_draw_players_small_loop(uint32_t player, uint32_t marker, uint32_t slot, float x, float z,
                                   ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DCA44, game::gfx::model_draw_player_unit_ctx_compact> model_draw_player_unit_ctx_compact{};
inline constexpr GameFunction<0x0C0DD5A8, game::gfx::model_draw_players_small_loop> model_draw_players_small_loop{};
}  // namespace vs2::game::call

// player_models.cpp
namespace vs2::game::gfx {
void model_draw_player_unit_ctx(uint32_t player, float scale);
void model_draw_ground_shadow(uint32_t player, int32_t layer, uint32_t orientation);
void model_draw_indexed_set6(uint32_t player, uint32_t /*unused*/, uint32_t view);
void model_draw_indexed_set10(uint32_t player, uint32_t /*unused*/, uint32_t view);
void model_draw_players_full_set(uint32_t player, ContextPointer context);
void model_draw_players_deferred_refresh(uint32_t player, ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DC934, game::gfx::model_draw_player_unit_ctx> model_draw_player_unit_ctx{};
inline constexpr GameFunction<0x0C0DCDC4, game::gfx::model_draw_ground_shadow> model_draw_ground_shadow{};
inline constexpr GameFunction<0x0C0DCF24, game::gfx::model_draw_indexed_set6> model_draw_indexed_set6{};
inline constexpr GameFunction<0x0C0DCFA0, game::gfx::model_draw_indexed_set10> model_draw_indexed_set10{};
inline constexpr GameFunction<0x0C0DD6AC, game::gfx::model_draw_players_full_set> model_draw_players_full_set{};
inline constexpr GameFunction<0x0C0DDACC, game::gfx::model_draw_players_deferred_refresh> model_draw_players_deferred_refresh{};
}  // namespace vs2::game::call

// player_shadow.cpp
namespace vs2::game::gfx {
int32_t draw_player_shadow(uint32_t player, uint32_t light, float x, float z, ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0DD01C, game::gfx::draw_player_shadow> model_draw_player_shadow{};
}  // namespace vs2::game::call

// polygon_header.cpp
namespace vs2::game::gfx {
int32_t pack_polygon_header(uint32_t address);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04EA00, game::gfx::pack_polygon_header> pvr_pack_polygon_header{};
}  // namespace vs2::game::call

// projection.cpp
namespace vs2::game::gfx {
void set_perspective(float aspect, float nearPlane, float farPlane, int32_t angle);
void set_viewport(float x0, float y0, float width, float height);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02A830, game::gfx::set_perspective> gfx_set_perspective{};
inline constexpr GameFunction<0x0C02AFE0, game::gfx::set_viewport> gfx_set_viewport{};
}  // namespace vs2::game::call

// pvr_access.cpp
namespace vs2::game::gfx {
uint32_t tex_find_bank_block(int32_t size, int16_t& bankOut);
uint32_t tex_claim_free_slot();
void tex_release_slot(uint32_t slot);
uint32_t tex_encode_addr(uint32_t address);
void sq_copy_words(uint32_t destination, uint32_t source, uint32_t bytes);
void cache_writeback_line(uint32_t);
int32_t pvr_write_reg(uint32_t offset, uint32_t value);
uint32_t pvr_read_reg(uint32_t offset);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0563E0, game::gfx::tex_find_bank_block> tex_find_bank_block{};
inline constexpr GameFunction<0x0C056560, game::gfx::tex_claim_free_slot> tex_claim_free_slot{};
inline constexpr GameFunction<0x0C05658C, game::gfx::tex_release_slot> tex_release_slot{};
inline constexpr GameFunction<0x0C0570DE, game::gfx::tex_encode_addr> tex_encode_addr{};
inline constexpr GameFunction<0x0C058A3E, game::gfx::sq_copy_words> sq_copy_words{};
inline constexpr GameFunction<0x0C058A4E, game::gfx::cache_writeback_line> cache_writeback_line{};
inline constexpr GameFunction<0x0C058AC4, game::gfx::pvr_write_reg> pvr_write_reg{};
inline constexpr GameFunction<0x0C058AF6, game::gfx::pvr_read_reg> pvr_read_reg{};
}  // namespace vs2::game::call

// pvr_error_handlers.cpp
namespace vs2::game::gfx {
uint32_t gfx_ta_dma_key_idle_wait();
uint32_t gfx_indirect_dispatch_pointer(uint32_t code);
uint32_t gfx_frame_dispatch_step(uint32_t kind);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0501BC, game::gfx::gfx_ta_dma_key_idle_wait> gfx_ta_dma_key_idle_wait{};
inline constexpr GameFunction<0x0C0579E8, game::gfx::gfx_indirect_dispatch_pointer> gfx_indirect_dispatch_pointer{};
inline constexpr GameFunction<0x0C058534, game::gfx::gfx_frame_dispatch_step> gfx_frame_dispatch_step{};
}  // namespace vs2::game::call

// pvr_frame_events.cpp
namespace vs2::game::gfx {
void ta_store_object_buffer_size(uint32_t codes);
void pvr_show_rendered_slot();
int32_t ta_start_slot_lists();
void pvr_start_render();
void ta_place_background_polygon();
uint32_t ta_object_buffer_bytes(uint32_t tiles);
void pvr_set_tile_regs(uint32_t width, uint32_t height, uint32_t parity);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C050F64, game::gfx::ta_store_object_buffer_size> ta_store_object_buffer_size{};
inline constexpr GameFunction<0x0C057A70, game::gfx::pvr_show_rendered_slot> pvr_show_rendered_slot{};
inline constexpr GameFunction<0x0C057BA0, game::gfx::ta_start_slot_lists> ta_start_slot_lists{};
inline constexpr GameFunction<0x0C057E4A, game::gfx::pvr_start_render> pvr_start_render{};
inline constexpr GameFunction<0x0C05841E, game::gfx::ta_place_background_polygon> ta_place_background_polygon{};
inline constexpr GameFunction<0x0C058D40, game::gfx::ta_object_buffer_bytes> ta_object_buffer_bytes{};
inline constexpr GameFunction<0x0C058D7C, game::gfx::pvr_set_tile_regs> pvr_set_tile_regs{};
}  // namespace vs2::game::call

// pvr_reset_wrappers.cpp
namespace vs2::game::gfx {
int32_t pvr_soft_reset_ta_core();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C057160, game::gfx::pvr_soft_reset_ta_core> pvr_soft_reset_ta_core{};
}  // namespace vs2::game::call

// region_array.cpp
namespace vs2::game::gfx {
void ta_build_region_array(uint32_t width, uint32_t height, uint32_t arrayIndex, uint32_t, uint32_t parity,
                           uint32_t tileOrder);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C058F60, game::gfx::ta_build_region_array> ta_build_region_array{};
}  // namespace vs2::game::call

// render_colour.cpp
namespace vs2::game::gfx {
void gfx_set_state_colour(float red, float green, float blue);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C114CF6, game::gfx::gfx_set_state_colour> gfx_set_state_colour{};
}  // namespace vs2::game::call

// render_slot_init.cpp
namespace vs2::game::gfx {
void gfx_init_slots();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0281C0, game::gfx::gfx_init_slots> gfx_init_slots{};
}  // namespace vs2::game::call

// render_slots.cpp
namespace vs2::game::gfx {
void gfx_refresh_slots();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028510, game::gfx::gfx_refresh_slots> gfx_refresh_slots{};
}  // namespace vs2::game::call

// render_state.cpp
namespace vs2::game::gfx {
void gfx_set_draw_rect(float first, float second, float third, float fourth);
uint32_t gfx_get_view_matrix();
float gfx_get_focal_length();
uint32_t gfx_get_matrix_block();
uint32_t gfx_get_mode_flags();
void gfx_set_blend_pair_clamped(float first, float second);
void gfx_set_blend_clamped(float value);
void gfx_set_color_rgb01(float first, float second, float third);
void gfx_set_color_alt_rgb01(float first, float second, float third);
void gfx_set_color_mask3(uint32_t mask);
void gfx_set_offset_vec3(float x, float y, float z);
void gfx_set_scale_pair(float first, float second);
void effect_reset_color();
uint32_t sprite_layer_get_field0(int32_t index);
uint32_t sprite_layer_get_field4(int32_t index);
uint32_t sprite_layer_get_count(int32_t index);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED3D8, game::gfx::gfx_set_draw_rect> gfx_set_draw_rect{};
inline constexpr GameFunction<0x0C114238, game::gfx::gfx_get_view_matrix> gfx_get_view_matrix{};
inline constexpr GameFunction<0x0C11428E, game::gfx::gfx_get_focal_length> gfx_get_focal_length{};
inline constexpr GameFunction<0x0C11442C, game::gfx::gfx_get_matrix_block> gfx_get_matrix_block{};
inline constexpr GameFunction<0x0C1147B0, game::gfx::gfx_get_mode_flags> gfx_get_mode_flags{};
inline constexpr GameFunction<0x0C114A1C, game::gfx::gfx_set_blend_pair_clamped> gfx_set_blend_pair_clamped{};
inline constexpr GameFunction<0x0C114A72, game::gfx::gfx_set_blend_clamped> gfx_set_blend_clamped{};
inline constexpr GameFunction<0x0C114A92, game::gfx::gfx_set_color_rgb01> gfx_set_color_rgb01{};
inline constexpr GameFunction<0x0C114B22, game::gfx::gfx_set_color_alt_rgb01> gfx_set_color_alt_rgb01{};
inline constexpr GameFunction<0x0C114BB2, game::gfx::gfx_set_color_mask3> gfx_set_color_mask3{};
inline constexpr GameFunction<0x0C114C2C, game::gfx::gfx_set_offset_vec3> gfx_set_offset_vec3{};
inline constexpr GameFunction<0x0C114E4E, game::gfx::gfx_set_scale_pair> gfx_set_scale_pair{};
inline constexpr GameFunction<0x0C116C64, game::gfx::effect_reset_color> effect_reset_color{};
inline constexpr GameFunction<0x0C12253A, game::gfx::sprite_layer_get_field0> sprite_layer_get_field0{};
inline constexpr GameFunction<0x0C12254C, game::gfx::sprite_layer_get_field4> sprite_layer_get_field4{};
inline constexpr GameFunction<0x0C122560, game::gfx::sprite_layer_get_count> sprite_layer_get_count{};
}  // namespace vs2::game::call

// render_state_defaults.cpp
namespace vs2::game::gfx {
void gfx_state_default_to_polygon_header(uint32_t state);
void gfx_state_default_to_packed_colours(uint32_t state);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025B20, game::gfx::gfx_state_default_to_polygon_header> gfx_state_default_to_polygon_header{};
inline constexpr GameFunction<0x0C025BF0, game::gfx::gfx_state_default_to_packed_colours> gfx_state_default_to_packed_colours{};
}  // namespace vs2::game::call

// render_state_snapshot.cpp
namespace vs2::game::gfx {
uint32_t snapshot_display_state(uint32_t table);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04B44C, game::gfx::snapshot_display_state> gfx_init_render_state_table{};
}  // namespace vs2::game::call

// slot_anim_sets.cpp
namespace vs2::game::gfx {
void player_load_slot_anim_sets(uint32_t slot, ContextPointer context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E137E, game::gfx::player_load_slot_anim_sets> player_load_slot_anim_sets{};
}  // namespace vs2::game::call

// sprite_draw.cpp
namespace vs2::game::gfx {
int32_t draw_sprite(SpriteInfo& sprite);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02C858, game::gfx::draw_sprite> gfx_draw_sprite{};
}  // namespace vs2::game::call

// sprite_layer_offset.cpp
namespace vs2::game::gfx {
void sprite_layer_clear_offset(int32_t layer);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122E2A, game::gfx::sprite_layer_clear_offset> gfx_find_sprite_layer_record{};
}  // namespace vs2::game::call

// sprite_layer_ramp.cpp
namespace vs2::game::gfx {
void sprite_layers_set_pos_offset(uint32_t steps);
void sprite_layers_set_pos_negated(uint32_t steps);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EC144, game::gfx::sprite_layers_set_pos_offset> sprite_layers_set_pos_offset{};
inline constexpr GameFunction<0x0C0EC190, game::gfx::sprite_layers_set_pos_negated> sprite_layers_set_pos_negated{};
}  // namespace vs2::game::call

// sprite_layer_reset.cpp
namespace vs2::game::gfx {
void gfx_clear_sprite_layer_slot();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122574, game::gfx::gfx_clear_sprite_layer_slot> gfx_clear_sprite_layer_slot{};
}  // namespace vs2::game::call

// sprite_layers.cpp
namespace vs2::game::gfx {
void sprite_layer_init(uint32_t table, uint32_t count);
uint32_t sprite_layer_find_free(int32_t layer);
uint32_t sprite_layer_alloc(int32_t layer, uint32_t x, uint32_t y, uint32_t frame);
int32_t sprite_layer_free_at_position(int32_t layer, uint32_t x, uint32_t y, uint32_t frame);
void sprite_layer_draw_with_offset(int32_t layer);
void sprite_layer_free_in_rect(int32_t layer, int32_t x0, int32_t y0, int32_t x1, int32_t y1);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122530, game::gfx::sprite_layer_init> sprite_layer_init{};
inline constexpr GameFunction<0x0C1225F6, game::gfx::sprite_layer_find_free> sprite_layer_find_free{};
inline constexpr GameFunction<0x0C122798, game::gfx::sprite_layer_alloc> sprite_layer_alloc{};
inline constexpr GameFunction<0x0C12287C, game::gfx::sprite_layer_free_at_position> sprite_layer_free_at_position{};
inline constexpr GameFunction<0x0C122924, game::gfx::sprite_layer_draw_with_offset> sprite_layer_draw_with_offset{};
inline constexpr GameFunction<0x0C122D4E, game::gfx::sprite_layer_free_in_rect> sprite_layer_free_in_rect{};
}  // namespace vs2::game::call

// sprite_quad.cpp
namespace vs2::game::gfx {
void sprite_quad_corners(SpriteInfo& sprite, CornerValues& xs, CornerValues& ys, float scaleX, float scaleY, float sine,
                         float cosine);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02D004, game::gfx::sprite_quad_corners> gfx_sprite_quad_corners{};
}  // namespace vs2::game::call

// stack_argument_setters.cpp
namespace vs2::game::gfx {
int32_t pvr_set_reg_0xb0(StackWord value);
int32_t pvr_set_reg_0x40(StackWord value);
uint32_t sprite_layer_alloc_flags(uint32_t layer, uint32_t x, uint32_t y, uint32_t frame, uint32_t flags);
void sprite_layer_set_words(int32_t layer, uint32_t first, uint32_t second, uint32_t third, uint32_t fourth);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04AD6E, game::gfx::pvr_set_reg_0xb0> pvr_set_reg_0xb0{};
inline constexpr GameFunction<0x0C04AF56, game::gfx::pvr_set_reg_0x40> pvr_set_reg_0x40{};
inline constexpr GameFunction<0x0C122756, game::gfx::sprite_layer_alloc_flags> sprite_layer_alloc_flags{};
inline constexpr GameFunction<0x0C122E6A, game::gfx::sprite_layer_set_words> sprite_layer_set_words{};
}  // namespace vs2::game::call

// store_queue.cpp
namespace vs2::game::gfx {
void store_queue_flush(uint32_t queueAddress);
void sq_copy_vertex_block(uint32_t destination, uint32_t source, uint32_t bytes);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0375AA, game::gfx::store_queue_flush> store_queue_flush{};
inline constexpr GameFunction<0x0C058A20, game::gfx::sq_copy_vertex_block> sq_copy_vertex_block{};
}  // namespace vs2::game::call

// subsystem_init.cpp
namespace vs2::game::gfx {
void kamui_init_state();
void effect_init_table();
void anim_slot_setup(uint32_t slot);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C057A20, game::gfx::kamui_init_state> kamui_init_state{};
inline constexpr GameFunction<0x0C09273A, game::gfx::effect_init_table> effect_init_table{};
inline constexpr GameFunction<0x0C0CB0A4, game::gfx::anim_slot_setup> anim_slot_setup{};
}  // namespace vs2::game::call

// ta_device_init.cpp
namespace vs2::game::gfx {
int32_t ta_init_device(uint32_t config);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0504E0, game::gfx::ta_init_device> ta_init_device{};
}  // namespace vs2::game::call

// ta_dma_queue.cpp
namespace vs2::game::gfx {
int32_t ta_dma_send_block(uint32_t destination, uint32_t source, uint32_t length, uint32_t options, uint32_t& entryOut);
int32_t ta_dma_start_next();
int32_t ta_dma_key_idle(uint32_t key);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0546A0, game::gfx::ta_dma_send_block> ta_dma_send_block{};
inline constexpr GameFunction<0x0C0548C0, game::gfx::ta_dma_start_next> ta_dma_start_next{};
inline constexpr GameFunction<0x0C0549F8, game::gfx::ta_dma_key_idle> ta_dma_key_idle{};
}  // namespace vs2::game::call

// ta_dma_reset.cpp
namespace vs2::game::gfx {
int32_t ta_dma_reset();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0545E2, game::gfx::ta_dma_reset> sdk_vblank_clear_flags{};
}  // namespace vs2::game::call

// ta_dma_wait.cpp
namespace vs2::game::gfx {
uint32_t ta_dma_wait_key_idle(uint32_t key);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C054A80, game::gfx::ta_dma_wait_key_idle> ta_dma_wait_key_idle{};
}  // namespace vs2::game::call

// ta_frame_lists.cpp
namespace vs2::game::gfx {
int32_t ta_queue_frame_lists();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04C120, game::gfx::ta_queue_frame_lists> ta_queue_frame_lists{};
}  // namespace vs2::game::call

// ta_list_flush.cpp
namespace vs2::game::gfx {
void ta_flush_lists_by_mask(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth, int32_t mask);
int32_t ta_list_flush_via_sq(uint32_t bank, int32_t list, uint32_t first, uint32_t second, uint32_t third,
                             uint32_t fourth);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0260D0, game::gfx::ta_flush_lists_by_mask> ta_flush_lists_by_mask{};
inline constexpr GameFunction<0x0C0516AA, game::gfx::ta_list_flush_via_sq> ta_list_flush_via_sq{};
}  // namespace vs2::game::call

// ta_list_layout.cpp
namespace vs2::game::gfx {
int32_t ta_layout_list_blocks(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent,
                              uint32_t translucentModifier, uint32_t punchThrough, uint32_t /*unused*/, uint32_t slots);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C051058, game::gfx::ta_layout_list_blocks> ta_layout_list_blocks{};
}  // namespace vs2::game::call

// ta_list_mask.cpp
namespace vs2::game::gfx {
int32_t build_list_mask(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent, uint32_t translucentModifier,
                        uint32_t punchThrough);
uint32_t pack_list_options(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent, uint32_t translucentModifier,
                           uint32_t punchThrough, uint32_t sizeMode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C050AF0, game::gfx::build_list_mask> ta_build_list_mask{};
inline constexpr GameFunction<0x0C050C36, game::gfx::pack_list_options> ta_pack_list_options{};
}  // namespace vs2::game::call

// ta_list_options.cpp
namespace vs2::game::gfx {
void set_list_options(StackWord packedOptions);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C059686, game::gfx::set_list_options> ta_set_list_options{};
}  // namespace vs2::game::call

// ta_list_setup_full.cpp
namespace vs2::game::gfx {
uint32_t gfx_ta_list_setup_full(uint32_t context, uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent,
                                uint32_t translucentModifier);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04FCEE, game::gfx::gfx_ta_list_setup_full> gfx_ta_list_setup_full{};
}  // namespace vs2::game::call

// ta_list_setup_partial.cpp
namespace vs2::game::gfx {
uint32_t gfx_ta_list_setup_partial(uint32_t config, uint32_t bufferBytes);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C050200, game::gfx::gfx_ta_list_setup_partial> gfx_ta_list_setup_partial{};
}  // namespace vs2::game::call

// ta_list_transfer.cpp
namespace vs2::game::gfx {
void ta_flush_pending_lists_except(uint32_t skippedList);
void ta_reset_state();
int32_t ta_dma_copy_block(uint32_t destination, uint32_t source, uint32_t bytes);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04BAE0, game::gfx::ta_flush_pending_lists_except> ta_flush_pending_lists_except{};
inline constexpr GameFunction<0x0C05150E, game::gfx::ta_reset_state> ta_reset_state{};
inline constexpr GameFunction<0x0C058B60, game::gfx::ta_dma_copy_block> ta_dma_copy_block{};
}  // namespace vs2::game::call

// ta_lists.cpp
namespace vs2::game::gfx {
void ta_select_list_block(uint32_t slot);
int32_t ta_write_fifo_word(uint32_t offset, uint32_t source, uint32_t bytes);
// The same for words held in C++: writes `count` words to video memory at `offset`.
void write_video_words(uint32_t offset, const uint32_t* words, uint32_t count);
void ta_write_dummy_object(uint32_t offset);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C050080, game::gfx::ta_select_list_block> ta_select_list_block{};
inline constexpr GameFunction<0x0C058AFC, game::gfx::ta_write_fifo_word> ta_write_fifo_word{};
inline constexpr GameFunction<0x0C058EE8, game::gfx::ta_write_dummy_object> ta_write_dummy_object{};
}  // namespace vs2::game::call

// ta_render_targets.cpp
namespace vs2::game::gfx {
int32_t ta_bind_render_targets(uint32_t first, uint32_t second, uint32_t custom, uint32_t word);
int32_t ta_reinitialise(uint32_t state);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04B8F6, game::gfx::ta_bind_render_targets> ta_bind_render_targets{};
inline constexpr GameFunction<0x0C051300, game::gfx::ta_reinitialise> ta_reinitialise{};
}  // namespace vs2::game::call

// ta_scene_defaults.cpp
namespace vs2::game::gfx {
void ta_setup_default_scene();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05AA20, game::gfx::ta_setup_default_scene> ta_setup_default_scene{};
}  // namespace vs2::game::call

// ta_vertex_parts.cpp
namespace vs2::game::gfx {
uint32_t ta_vertex_append_offset(uint32_t header, uint32_t index, uint32_t offsetColour);
uint32_t ta_vertex_append_packed_uv(uint32_t header, uint32_t index, uint32_t uv);
uint32_t ta_vertex_append_uv(uint32_t header, uint32_t index, uint32_t u, uint32_t v);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0526A8, game::gfx::ta_vertex_append_offset> ta_vertex_append_offset{};
inline constexpr GameFunction<0x0C0526BC, game::gfx::ta_vertex_append_packed_uv> ta_vertex_append_packed_uv{};
inline constexpr GameFunction<0x0C0526F0, game::gfx::ta_vertex_append_uv> ta_vertex_append_uv{};
}  // namespace vs2::game::call

// team_stats_panel.cpp
namespace vs2::game::gfx {
void draw_team_stats_panel(ContextPointer context, uint32_t row, uint32_t firstCode, uint32_t secondCode, int32_t mode,
                           uint32_t x, uint32_t y);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EB610, game::gfx::draw_team_stats_panel> hud_draw_team_stats_panel{};
}  // namespace vs2::game::call

// text_glyphs.cpp
namespace vs2::game::gfx {
int32_t text_match_token(uint32_t bank, uint32_t cursor, uint32_t token);
void text_char_grid_cell(uint32_t character, uint8_t& rowOut, int8_t& columnOut);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C108134, game::gfx::text_match_token> text_match_token{};
inline constexpr GameFunction<0x0C108566, game::gfx::text_char_grid_cell> text_char_grid_cell{};
}  // namespace vs2::game::call

// text_print.cpp
namespace vs2::game::gfx {
void text_print_at(uint32_t layer, uint32_t x, uint32_t y, uint32_t text);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8CE8, game::gfx::text_print_at> text_print_at{};
}  // namespace vs2::game::call

// text_sprites.cpp
namespace vs2::game::gfx {
void hud_draw_number_alpha(int32_t x, int32_t y, int32_t value, uint32_t alternate, float alpha);
void text_put_char(uint32_t x, uint32_t y, int8_t& letter);
void text_clear_char(uint32_t x, uint32_t y, int8_t& letter);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C081B8A, game::gfx::hud_draw_number_alpha> hud_draw_number_alpha{};
inline constexpr GameFunction<0x0C0CCA9E, game::gfx::text_put_char> text_put_char{};
inline constexpr GameFunction<0x0C0CCB08, game::gfx::text_clear_char> text_clear_char{};
}  // namespace vs2::game::call

// texture_acquire.cpp
namespace vs2::game::gfx {
int32_t tex_slot_acquire_ref(uint32_t table, uint32_t palettes, uint32_t index, int32_t mode);
int32_t tex_load_part_textures(uint32_t model, uint32_t table, uint32_t first, uint32_t& resume, int32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02BFCC, game::gfx::tex_slot_acquire_ref> tex_slot_acquire_ref{};
inline constexpr GameFunction<0x0C03B200, game::gfx::tex_load_part_textures> tex_load_part_textures{};
}  // namespace vs2::game::call

// texture_bank_slot.cpp
namespace vs2::game::gfx {
uint32_t bank_slot_alloc(uint32_t descriptor);
uint32_t fb_offset_convert(uint32_t address);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0551B2, game::gfx::bank_slot_alloc> tex_fb_free_mem_query{};
inline constexpr GameFunction<0x0C057100, game::gfx::fb_offset_convert> tex_fb_free_mark{};
}  // namespace vs2::game::call

// texture_block_bitmap.cpp
namespace vs2::game::gfx {
void free_entry_blocks(uint32_t index);
int32_t find_free_block_run(uint32_t mode, uint32_t bytes);
void mark_block_run_used(uint32_t first, uint32_t bytes);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025680, game::gfx::free_entry_blocks> tex_free_entry_blocks{};
inline constexpr GameFunction<0x0C025750, game::gfx::find_free_block_run> tex_find_free_block_run{};
inline constexpr GameFunction<0x0C025810, game::gfx::mark_block_run_used> tex_mark_block_run_used{};
}  // namespace vs2::game::call

// texture_block_slots.cpp
namespace vs2::game::gfx {
uint32_t bind_block_slots(uint32_t block, uint32_t sources, uint32_t palettes);
uint32_t release_block_slots(uint32_t block);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03C9C0, game::gfx::bind_block_slots> tex_bind_block_slots{};
inline constexpr GameFunction<0x0C03CAA0, game::gfx::release_block_slots> tex_release_block_slots{};
}  // namespace vs2::game::call

// texture_blocks.cpp
namespace vs2::game::gfx {
void tex_slot_clear(int32_t index);
int32_t tex_banks_reset();
int32_t tex_free_block(uint32_t address);
int32_t tex_bank_alloc_kind_block(uint32_t bank_index, int32_t size, uint32_t owner, uint32_t kind);
int32_t tex_bank_alloc_block(uint32_t bank_index, int32_t size, uint32_t owner);
int32_t tex_bank_free_block(uint32_t bank_index, uint32_t block_address);
void tex_move_through_buffer(uint32_t destination, uint32_t source, uint32_t size);
void tex_block_list_sort(uint32_t head, uint32_t tail);
int32_t tex_bank_compact(uint32_t free_head, uint32_t free_tail, uint32_t used_head, uint32_t /*used_tail*/);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025500, game::gfx::tex_slot_clear> tex_slot_clear{};
inline constexpr GameFunction<0x0C054B20, game::gfx::tex_banks_reset> tex_banks_reset{};
inline constexpr GameFunction<0x0C0552FA, game::gfx::tex_free_block> tex_free_block{};
inline constexpr GameFunction<0x0C055DF2, game::gfx::tex_bank_alloc_kind_block> tex_bank_alloc_kind_block{};
inline constexpr GameFunction<0x0C055FCA, game::gfx::tex_bank_alloc_block> tex_bank_alloc_block{};
inline constexpr GameFunction<0x0C05641C, game::gfx::tex_bank_free_block> tex_bank_free_block{};
inline constexpr GameFunction<0x0C05664A, game::gfx::tex_move_through_buffer> tex_move_through_buffer{};
inline constexpr GameFunction<0x0C056740, game::gfx::tex_block_list_sort> tex_block_list_sort{};
inline constexpr GameFunction<0x0C0567EC, game::gfx::tex_bank_compact> tex_bank_compact{};
}  // namespace vs2::game::call

// texture_commands.cpp
namespace vs2::game::gfx {
int32_t gfx_run_texture_commands(uint32_t record, uint32_t slots, uint32_t table);
void gfx_walk_command_tree(uint32_t node, uint32_t slots, uint32_t table);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03C7A0, game::gfx::gfx_run_texture_commands> gfx_run_texture_commands{};
inline constexpr GameFunction<0x0C03C960, game::gfx::gfx_walk_command_tree> gfx_walk_command_tree{};
}  // namespace vs2::game::call

// texture_entry_attributes.cpp
namespace vs2::game::gfx {
void merge_slot_attributes(uint32_t descriptor, uint32_t entry);
uint32_t call_event_callback(uint32_t index);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0252E0, game::gfx::merge_slot_attributes> tex_merge_slot_attr_into_descriptor{};
inline constexpr GameFunction<0x0C0589D2, game::gfx::call_event_callback> tex_index_table_lookup{};
}  // namespace vs2::game::call

// texture_format.cpp
namespace vs2::game::gfx {
int32_t tex_compute_format_descriptor(uint32_t descriptor, uint32_t width, uint32_t height, uint32_t type);
uint32_t tex_size_twiddled(uint32_t descriptor);
uint32_t tex_size_vq(uint32_t descriptor);
uint32_t tex_size_palettized(uint32_t descriptor);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04DAA8, game::gfx::tex_compute_format_descriptor> tex_compute_format_descriptor{};
inline constexpr GameFunction<0x0C04DE80, game::gfx::tex_size_twiddled> tex_size_twiddled{};
inline constexpr GameFunction<0x0C04DED4, game::gfx::tex_size_vq> tex_size_vq{};
inline constexpr GameFunction<0x0C04DF32, game::gfx::tex_size_palettized> tex_size_palettized{};
}  // namespace vs2::game::call

// texture_groups.cpp
namespace vs2::game::gfx {
int32_t tex_bank_release_slot_block(uint32_t descriptor);
int32_t tex_bank_list_rebuild(uint32_t bank, int32_t size, uint32_t owner);
int32_t tex_bank_list_remove_release(uint32_t bank, uint32_t address, int32_t size, uint32_t owner, uint32_t flag2,
                                     uint32_t flag4);
// How a texture group of one size is laid out: its code in the group flags, the bytes and the number of slots.
struct BankLayout {
    uint32_t code, slotBytes, word8, word12, slots;
};
int32_t tex_bank_size_divide(BankLayout& layout, uint32_t descriptor);
uint32_t tex_bank_reset_entry();
void tex_banks_reset_range(uint32_t group);
void tex_bank_head_store(uint32_t list, uint32_t group);
uint32_t tex_bank_list_unlink(uint32_t list, uint32_t group);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0553F0, game::gfx::tex_bank_release_slot_block> tex_bank_release_slot_block{};
inline constexpr GameFunction<0x0C05610C, game::gfx::tex_bank_list_rebuild> tex_bank_list_rebuild{};
inline constexpr GameFunction<0x0C056A12, game::gfx::tex_bank_list_remove_release> tex_bank_list_remove_release{};
inline constexpr GameFunction<0x0C056D60, game::gfx::tex_bank_size_divide> tex_bank_size_divide{};
inline constexpr GameFunction<0x0C056E88, game::gfx::tex_bank_reset_entry> tex_bank_reset_entry{};
inline constexpr GameFunction<0x0C056EE0, game::gfx::tex_banks_reset_range> tex_banks_reset_range{};
inline constexpr GameFunction<0x0C056F06, game::gfx::tex_bank_head_store> tex_bank_head_store{};
inline constexpr GameFunction<0x0C056F18, game::gfx::tex_bank_list_unlink> tex_bank_list_unlink{};
}  // namespace vs2::game::call

// texture_misc.cpp
namespace vs2::game::gfx {
void tex_refresh_all();
uint32_t gfx_tex_bind_all(uint32_t table, uint32_t second);
uint32_t gfx_tex_query_all(uint32_t table);
uint32_t gfx_tex_release_all(uint32_t table, uint32_t second);
uint32_t tex_alloc_by_format(uint32_t descriptor, uint32_t width, uint32_t height, uint32_t type);
int32_t tex_free_slot(uint32_t descriptor);
uint32_t tex_compute_data_size(uint32_t descriptor);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025320, game::gfx::tex_refresh_all> tex_refresh_all{};
inline constexpr GameFunction<0x0C02C308, game::gfx::gfx_tex_bind_all> gfx_tex_bind_all{};
inline constexpr GameFunction<0x0C02C474, game::gfx::gfx_tex_query_all> gfx_tex_query_all{};
inline constexpr GameFunction<0x0C02C756, game::gfx::gfx_tex_release_all> gfx_tex_release_all{};
inline constexpr GameFunction<0x0C04D28C, game::gfx::tex_alloc_by_format> tex_alloc_by_format{};
inline constexpr GameFunction<0x0C04D908, game::gfx::tex_free_slot> tex_free_slot{};
inline constexpr GameFunction<0x0C04DE26, game::gfx::tex_compute_data_size> tex_compute_data_size{};
}  // namespace vs2::game::call

// texture_pixel_dim.cpp
namespace vs2::game::gfx {
void dim_texture_pixels(uint32_t header, uint32_t pixels);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C123B76, game::gfx::dim_texture_pixels> engine_bit_test_1024{};
}  // namespace vs2::game::call

// texture_pool.cpp
namespace vs2::game::gfx {
void tex_pool_reset();
void tex_slots_flush();
void gfx_init_bitmap(uint32_t base, int32_t bits, int32_t entries);
void gfx_tex_header_init(uint32_t header, uint32_t slot);
int32_t tex_alloc_bitmap_bit();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025070, game::gfx::tex_pool_reset> tex_pool_reset{};
inline constexpr GameFunction<0x0C025530, game::gfx::tex_slots_flush> tex_slots_flush{};
inline constexpr GameFunction<0x0C02BEE0, game::gfx::gfx_init_bitmap> gfx_init_bitmap{};
inline constexpr GameFunction<0x0C02D1FA, game::gfx::gfx_tex_header_init> gfx_tex_header_init{};
inline constexpr GameFunction<0x0C02D28E, game::gfx::tex_alloc_bitmap_bit> tex_alloc_bitmap_bit{};
}  // namespace vs2::game::call

// texture_pool_init.cpp
namespace vs2::game::gfx {
void tex_pool_init(uint32_t base, int32_t slots, int32_t entries);
void tex_load_builtin();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C024FD0, game::gfx::tex_pool_init> tex_pool_init{};
inline constexpr GameFunction<0x0C0255B0, game::gfx::tex_load_builtin> tex_load_builtin{};
}  // namespace vs2::game::call

// texture_release.cpp
namespace vs2::game::gfx {
int32_t gfx_tex_release_slot(uint32_t table, uint32_t /*unused*/, uint32_t index, int32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02C550, game::gfx::gfx_tex_release_slot> gfx_tex_release_slot{};
}  // namespace vs2::game::call

// texture_reload.cpp
namespace vs2::game::gfx {
int32_t tex_reload_slot_attributes(uint32_t table, uint32_t index, int32_t mode);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02C3A8, game::gfx::tex_reload_slot_attributes> tex_reload_slot_attributes{};
}  // namespace vs2::game::call

// texture_slots.cpp
namespace vs2::game::gfx {
int32_t tex_load_slot(uint32_t header, uint32_t slot, uint32_t data);
void tex_set_active_bank(uint32_t bank);
int32_t tex_alloc_index();
void tex_free_index(int32_t index);
void tex_get_slot_attr(uint32_t descriptor, uint32_t slot);
void tex_slots_setup(uint32_t table, int32_t count);
void tex_slot_compute_regs(uint32_t slot);
void tex_apply_default_attr(uint32_t descriptor);
void tex_entry_table_init(uint32_t table, uint32_t count);
void tex_set_alloc_context(uint32_t context);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C024F50, game::gfx::tex_load_slot> tex_load_slot{};
inline constexpr GameFunction<0x0C0250D0, game::gfx::tex_set_active_bank> tex_set_active_bank{};
inline constexpr GameFunction<0x0C025230, game::gfx::tex_alloc_index> tex_alloc_index{};
inline constexpr GameFunction<0x0C0252B0, game::gfx::tex_free_index> tex_free_index{};
inline constexpr GameFunction<0x0C025410, game::gfx::tex_get_slot_attr> tex_get_slot_attr{};
inline constexpr GameFunction<0x0C025440, game::gfx::tex_slots_setup> tex_slots_setup{};
inline constexpr GameFunction<0x0C025470, game::gfx::tex_slot_compute_regs> tex_slot_compute_regs{};
inline constexpr GameFunction<0x0C0255E0, game::gfx::tex_apply_default_attr> tex_apply_default_attr{};
inline constexpr GameFunction<0x0C025630, game::gfx::tex_entry_table_init> tex_entry_table_init{};
inline constexpr GameFunction<0x0C0258D0, game::gfx::tex_set_alloc_context> tex_set_alloc_context{};
}  // namespace vs2::game::call

// texture_small_vq.cpp
namespace vs2::game::gfx {
uint32_t gfx_tex_size_from_header(uint32_t header);
uint32_t gfx_tex_load_dma_copy(uint32_t destination, uint32_t source, uint32_t width, uint32_t flags);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04DFBC, game::gfx::gfx_tex_size_from_header> gfx_tex_size_from_header{};
inline constexpr GameFunction<0x0C04E0C0, game::gfx::gfx_tex_load_dma_copy> gfx_tex_load_dma_copy{};
}  // namespace vs2::game::call

// tile_accelerator.cpp
namespace vs2::game::gfx {
void dma_reset_ch2();
void ta_write_header_word(uint32_t /*unused*/, uint32_t param);
int32_t sb_g2apro_set(uint32_t first, uint32_t second);
int32_t ta_set_clip_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
int32_t ta_set_tile_count_minus1(int32_t count);
int32_t tex_size_log2_code(int32_t width, int32_t height);
int32_t ta_list_remaining_words(int32_t list);
int32_t ta_get_init_state();
void ta_set_isp_flags(uint32_t mode, uint32_t flagB, uint32_t flagA);
int32_t ta_classify_polygon_type(uint32_t ispBits);
int32_t ta_init_default_state();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025930, game::gfx::dma_reset_ch2> dma_reset_ch2{};
inline constexpr GameFunction<0x0C026150, game::gfx::ta_write_header_word> ta_write_header_word{};
inline constexpr GameFunction<0x0C0436C8, game::gfx::sb_g2apro_set> sb_g2apro_set{};
inline constexpr GameFunction<0x0C04B082, game::gfx::ta_set_clip_rect> ta_set_clip_rect{};
inline constexpr GameFunction<0x0C04B386, game::gfx::ta_set_tile_count_minus1> ta_set_tile_count_minus1{};
inline constexpr GameFunction<0x0C04DD80, game::gfx::tex_size_log2_code> tex_size_log2_code{};
inline constexpr GameFunction<0x0C050472, game::gfx::ta_list_remaining_words> ta_list_remaining_words{};
inline constexpr GameFunction<0x0C051508, game::gfx::ta_get_init_state> ta_get_init_state{};
inline constexpr GameFunction<0x0C052660, game::gfx::ta_set_isp_flags> ta_set_isp_flags{};
inline constexpr GameFunction<0x0C05268A, game::gfx::ta_classify_polygon_type> ta_classify_polygon_type{};
inline constexpr GameFunction<0x0C05270C, game::gfx::ta_init_default_state> ta_init_default_state{};
}  // namespace vs2::game::call

// triangle_normal_offset.cpp
namespace vs2::game::gfx {
void triangle_normal_offsets(float& plusX, float& plusY, float& plusZ, float& minusX, float x0, float y0,
                             float z0, float x1, float y1, float z1, float x2, float y2, float z2, float distance,
                             float& minusY, float& minusZ);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CC000, game::gfx::triangle_normal_offsets> gfx_triangle_normal_offsets{};
}  // namespace vs2::game::call

// vertex_normals.cpp
namespace vs2::game::gfx {
void strip_compute_normals(uint32_t strip);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CC0E4, game::gfx::strip_compute_normals> goal_net_compute_normals{};
}  // namespace vs2::game::call

// video_timing.cpp
namespace vs2::game::gfx {
// The timing description of a video mode: 63 words, named by VideoTiming in video_timing.cpp.
struct VideoTimingWords {
    uint32_t word[63] = {};
};
void pvr_set_video_timing(VideoTimingWords timing);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05A120, game::gfx::pvr_set_video_timing> pvr_set_video_timing{};
}  // namespace vs2::game::call

// video_timing_apply.cpp
namespace vs2::game::gfx {
void gfx_apply_video_timing();
void gfx_apply_video_timing_tail();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05A400, game::gfx::gfx_apply_video_timing> gfx_apply_video_timing{};
inline constexpr GameFunction<0x0C05A744, game::gfx::gfx_apply_video_timing_tail> gfx_apply_video_timing_tail{};
}  // namespace vs2::game::call

// view_defaults.cpp
namespace vs2::game::gfx {
void gfx_set_offset_and_fov();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11446C, game::gfx::gfx_set_offset_and_fov> gfx_set_offset_and_fov{};
}  // namespace vs2::game::call

// view_state.cpp
namespace vs2::game::gfx {
void gfx_apply_view_state();
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C114894, game::gfx::gfx_apply_view_state> gfx_apply_view_state{};
}  // namespace vs2::game::call

// viewport.cpp
namespace vs2::game::gfx {
void gfx_screen_matrix(uint32_t out);
void gfx_set_ctx_1(float value);
void gfx_build_lut();
void gfx_set_active_ctx(float value);
void gfx_set_viewport_rect(math::Vec3& size);
void gfx_set_clip_planes(float first, float second);
void gfx_set_draw_source_mode_bits(uint32_t mode);
void gfx_set_draw_emit_sign(int32_t mode);
void gfx_set_scale_inv(float first, float second);
void gfx_tex_free_index(int32_t index);
void gfx_set_line_segment_length(float value);
void gfx_set_line_width(float value);
void gfx_clip_intersect_near(LinePoint& from, LinePoint& to, LinePoint& out);
int32_t gfx_line_outcode(LinePoint& point);
void gfx_clip_point_to_x_slope(LinePoint& from, LinePoint& to, LinePoint& out, float slope);
void gfx_clip_point_to_y_slope(LinePoint& from, LinePoint& to, LinePoint& out, float slope);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02AF00, game::gfx::gfx_screen_matrix> gfx_screen_matrix{};
inline constexpr GameFunction<0x0C02B420, game::gfx::gfx_set_ctx_1> gfx_set_ctx_1{};
inline constexpr GameFunction<0x0C02B500, game::gfx::gfx_build_lut> gfx_build_lut{};
inline constexpr GameFunction<0x0C02B690, game::gfx::gfx_set_active_ctx> gfx_set_active_ctx{};
inline constexpr GameFunction<0x0C02B6F0, game::gfx::gfx_set_viewport_rect> gfx_set_viewport_rect{};
inline constexpr GameFunction<0x0C02B800, game::gfx::gfx_set_clip_planes> gfx_set_clip_planes{};
inline constexpr GameFunction<0x0C02BD80, game::gfx::gfx_set_draw_source_mode_bits> gfx_set_draw_source_mode_bits{};
inline constexpr GameFunction<0x0C02BDB0, game::gfx::gfx_set_draw_emit_sign> gfx_set_draw_emit_sign{};
inline constexpr GameFunction<0x0C02C7F6, game::gfx::gfx_set_scale_inv> gfx_set_scale_inv{};
inline constexpr GameFunction<0x0C02D32C, game::gfx::gfx_tex_free_index> gfx_tex_free_index{};
inline constexpr GameFunction<0x0C02D3E0, game::gfx::gfx_set_line_segment_length> gfx_set_line_segment_length{};
inline constexpr GameFunction<0x0C02D3F0, game::gfx::gfx_set_line_width> gfx_set_line_width{};
inline constexpr GameFunction<0x0C02D770, game::gfx::gfx_clip_intersect_near> gfx_clip_intersect_near{};
inline constexpr GameFunction<0x0C02D7B0, game::gfx::gfx_line_outcode> gfx_line_outcode{};
inline constexpr GameFunction<0x0C02D870, game::gfx::gfx_clip_point_to_x_slope> gfx_clip_point_to_x_slope{};
inline constexpr GameFunction<0x0C02D900, game::gfx::gfx_clip_point_to_y_slope> gfx_clip_point_to_y_slope{};
}  // namespace vs2::game::call

// display_config.cpp
namespace vs2::game::gfx {
int32_t gfx_init_device_buffers(int32_t opaque, int32_t opaqueModifier, int32_t translucent, int32_t translucentModifier);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C026520, game::gfx::gfx_init_device_buffers> gfx_init_device_buffers{};
}  // namespace vs2::game::call

// frame_buffer_init.cpp
namespace vs2::game::gfx {
uint32_t gfx_init_frame_buffers_and_builtin_texture(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
}  // namespace vs2::game::gfx
namespace vs2::game::call {
inline constexpr GameFunction<0x0C025CA0, game::gfx::gfx_init_frame_buffers_and_builtin_texture> gfx_init_frame_buffers_and_builtin_texture{};
}  // namespace vs2::game::call
