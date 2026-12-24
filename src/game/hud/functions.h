// Functions of src/game/hud that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// backdrop_scroll.cpp
namespace vs2::game::hud {
void backdrop_follow_camera(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EA0EC, game::hud::backdrop_follow_camera> backdrop_follow_camera{};
}  // namespace vs2::game::call

// banner_slots_release.cpp
namespace vs2::game::hud {
void load_banner_codes(uint32_t banner, uint32_t codeA, uint32_t codeB, uint32_t codeC);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C116354, game::hud::load_banner_codes> hud_release_banner_slots{};
}  // namespace vs2::game::call

// banner_time.cpp
namespace vs2::game::hud {
void draw_banner_with_time(uint32_t layer, uint32_t seconds, uint32_t x, uint32_t y);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E981A, game::hud::draw_banner_with_time> hud_draw_banner_with_number{};
}  // namespace vs2::game::call

// banners.cpp
namespace vs2::game::hud {
void hide_meter_text(uint32_t slot);
void hide_panel_four();
void draw_score_row(ContextPointer context);
void reset_layer_offsets();
void draw_team_panels();
void show_clock_each_second(ContextPointer context);
void draw_banner_frame();
void show_time_banner(ContextPointer context);
void show_golden_banner();
void show_time_up();
void show_half_time();
void show_result_banner(ContextPointer context);
void show_message_18404();
void show_message_19376();
void tick_banner_seconds(int32_t frames);
void draw_banner_box();
void show_boxed_message_19376();
void draw_score_line(ContextPointer context);
void draw_score_frame();
void clear_banner_rows();
void place_scaled_panels();
void clear_stat_boxes();
void draw_minute_marker(ContextPointer context, uint32_t side, int32_t frames);
void clear_player_card(ContextPointer context);
void draw_side_scores(ContextPointer context);
void draw_caption_bars(ContextPointer context);
void draw_team_header(ContextPointer context);
void clear_centred_box();
void clear_corner_box();
void reset_gauge_layers(ContextPointer context);
void place_panel_cells(uint32_t layer);
void hide_side_markers(uint32_t sideArgument);
void hide_side_markers_b(uint32_t sideArgument);
void draw_countdown_seconds(ContextPointer context);
void draw_sprite_row(uint32_t sprites, float x, float y, float alpha);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09B44C, game::hud::hide_meter_text> hud_hide_meter_text{};
inline constexpr GameFunction<0x0C0A5E44, game::hud::hide_panel_four> hud_place_panel_four_cells{};
inline constexpr GameFunction<0x0C0A5E50, game::hud::draw_score_row> hud_draw_score_row{};
inline constexpr GameFunction<0x0C0E8BA4, game::hud::reset_layer_offsets> hud_reset_layer_offsets{};
inline constexpr GameFunction<0x0C0E8E74, game::hud::draw_team_panels> hud_draw_team_panels{};
inline constexpr GameFunction<0x0C0E98F8, game::hud::show_clock_each_second> hud_show_clock_each_second{};
inline constexpr GameFunction<0x0C0E994C, game::hud::draw_banner_frame> hud_draw_banner_frame{};
inline constexpr GameFunction<0x0C0E99A6, game::hud::show_time_banner> hud_show_time_banner{};
inline constexpr GameFunction<0x0C0E9A34, game::hud::show_golden_banner> hud_show_golden_banner{};
inline constexpr GameFunction<0x0C0E9ABE, game::hud::show_time_up> hud_show_time_up{};
inline constexpr GameFunction<0x0C0E9AEC, game::hud::show_half_time> hud_show_half_time{};
inline constexpr GameFunction<0x0C0E9B94, game::hud::show_result_banner> hud_show_result_banner{};
inline constexpr GameFunction<0x0C0E9CE2, game::hud::show_message_18404> hud_show_message_18404{};
inline constexpr GameFunction<0x0C0E9D7C, game::hud::show_message_19376> hud_show_message_19376{};
inline constexpr GameFunction<0x0C0E9DAE, game::hud::tick_banner_seconds> hud_tick_banner_seconds{};
inline constexpr GameFunction<0x0C0E9E3C, game::hud::draw_banner_box> hud_draw_banner_box{};
inline constexpr GameFunction<0x0C0E9E82, game::hud::show_boxed_message_19376> hud_show_boxed_message_19376{};
inline constexpr GameFunction<0x0C0E9EBC, game::hud::draw_score_line> hud_draw_score_line{};
inline constexpr GameFunction<0x0C0E9F58, game::hud::draw_score_frame> hud_clear_score_frame{};
inline constexpr GameFunction<0x0C0E9FEE, game::hud::clear_banner_rows> hud_clear_banner_rows{};
inline constexpr GameFunction<0x0C0EA02E, game::hud::place_scaled_panels> hud_place_scaled_panels{};
inline constexpr GameFunction<0x0C0EA7D4, game::hud::clear_stat_boxes> hud_clear_stat_boxes{};
inline constexpr GameFunction<0x0C0EA90C, game::hud::draw_minute_marker> hud_draw_minute_marker{};
inline constexpr GameFunction<0x0C0EAA64, game::hud::clear_player_card> hud_clear_player_card{};
inline constexpr GameFunction<0x0C0EAB7C, game::hud::draw_side_scores> hud_draw_side_scores{};
inline constexpr GameFunction<0x0C0EAC5E, game::hud::draw_caption_bars> hud_draw_caption_bars{};
inline constexpr GameFunction<0x0C0EAF7C, game::hud::draw_team_header> hud_draw_team_header{};
inline constexpr GameFunction<0x0C0EAFF4, game::hud::clear_centred_box> hud_clear_centred_box{};
inline constexpr GameFunction<0x0C0EB0C2, game::hud::clear_corner_box> hud_clear_corner_box{};
inline constexpr GameFunction<0x0C0EC024, game::hud::reset_gauge_layers> hud_reset_gauge_layers{};
inline constexpr GameFunction<0x0C0ECB9C, game::hud::place_panel_cells> hud_place_panel_cells{};
inline constexpr GameFunction<0x0C10742A, game::hud::hide_side_markers> hud_hide_side_markers{};
inline constexpr GameFunction<0x0C107486, game::hud::hide_side_markers_b> hud_hide_second_side_markers{};
inline constexpr GameFunction<0x0C1085D4, game::hud::draw_countdown_seconds> hud_draw_countdown_seconds{};
inline constexpr GameFunction<0x0C10DF1C, game::hud::draw_sprite_row> hud_draw_sprite_row{};
}  // namespace vs2::game::call

// blend_steps.cpp
namespace vs2::game::hud {
uint32_t blend_word(uint32_t record, uint32_t from, uint32_t to);
uint32_t blend_byte(uint32_t record, uint32_t from, uint32_t to);
float blend_floats(float a, float b, float c, float d);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093750, game::hud::blend_word> hud_word_diff_packed{};
inline constexpr GameFunction<0x0C093772, game::hud::blend_byte> hud_word_diff_high_byte{};
inline constexpr GameFunction<0x0C093796, game::hud::blend_floats> hud_float_fmac_return{};
}  // namespace vs2::game::call

// bordered_stat_panel.cpp
namespace vs2::game::hud {
uint32_t draw_bordered_stat_panel(ContextPointer context, uint32_t panel);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08BB5A, game::hud::draw_bordered_stat_panel> hud_draw_bordered_stat_panel{};
}  // namespace vs2::game::call

// bracket_lines.cpp
namespace vs2::game::hud {
void draw_bracket_line(float x0, float y0, float x1, float y1, ContextPointer context);
void draw_tournament_bracket(uint32_t bracket, uint32_t frames, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08E87A, game::hud::draw_bracket_line> hud_draw_bracket_line{};
inline constexpr GameFunction<0x0C108FE2, game::hud::draw_tournament_bracket> hud_draw_tournament_bracket{};
}  // namespace vs2::game::call

// card_frame.cpp
namespace vs2::game::hud {
void draw_card_frame(ContextPointer context, uint32_t sideArgument);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EA27E, game::hud::draw_card_frame> hud_draw_card_frame{};
}  // namespace vs2::game::call

// cell_blink_draw.cpp
namespace vs2::game::hud {
void cell_blink_draw(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t layerArgument);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09BD68, game::hud::cell_blink_draw> hud_cell_blink_draw{};
}  // namespace vs2::game::call

// cell_blink_phase.cpp
namespace vs2::game::hud {
uint32_t cell_blink_phase(uint32_t state);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09BFB2, game::hud::cell_blink_phase> hud_cell_blink_phase{};
}  // namespace vs2::game::call

// cell_icons.cpp
namespace vs2::game::hud {
void draw_framed_bar(uint32_t column, uint32_t row, uint32_t width, uint32_t frame, float alpha, uint32_t highlighted);
void draw_framed_box(uint32_t content, uint32_t style, float x, float y, float width, float alpha);
void draw_cell_icon(ContextPointer context, uint32_t column, uint32_t row, uint32_t kind, uint32_t animated);
void draw_icon_strip(uint32_t column, uint32_t row, uint32_t kind);
void draw_cell_number(uint32_t column, uint32_t row, int32_t value);
void draw_capped_signed_number(int32_t value, float x, float y);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08BFD0, game::hud::draw_framed_bar> hud_draw_framed_bar{};
inline constexpr GameFunction<0x0C08C0E2, game::hud::draw_framed_box> hud_draw_framed_box{};
inline constexpr GameFunction<0x0C08C1FC, game::hud::draw_cell_icon> hud_draw_cell_icon{};
inline constexpr GameFunction<0x0C08C294, game::hud::draw_icon_strip> hud_draw_icon_strip{};
inline constexpr GameFunction<0x0C08C302, game::hud::draw_cell_number> hud_draw_cell_number{};
inline constexpr GameFunction<0x0C08C3C4, game::hud::draw_capped_signed_number> hud_draw_signed_number{};
}  // namespace vs2::game::call

// clock_asset_block.cpp
namespace vs2::game::hud {
uint32_t alloc_centred_sprite();
void bind_clock_asset_block(uint32_t variant, uint32_t id);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E9D1C, game::hud::alloc_centred_sprite> hud_alloc_sprite_18403{};
inline constexpr GameFunction<0x0C116A08, game::hud::bind_clock_asset_block> hud_bind_asset_block_28695{};
}  // namespace vs2::game::call

// clock_word.cpp
namespace vs2::game::hud {
int32_t bcd_weekday(uint32_t yearDigits, uint32_t monthDigits, uint32_t dayDigits);
void clock_word(uint32_t& out);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A0A8, game::hud::bcd_weekday> util_bcd_weekday{};
inline constexpr GameFunction<0x0C10CED4, game::hud::clock_word> hud_read_clock_word{};
}  // namespace vs2::game::call

// code_entry.cpp
namespace vs2::game::hud {
uint32_t place_entry_label(uint32_t indexArgument);
void draw_entry_character(ContextPointer context, uint32_t entry, uint32_t mode, uint32_t character, uint32_t selected);
void code_entry_sequence0(ContextPointer context, uint32_t entry, uint32_t side);
void code_entry_sequence1(ContextPointer context, uint32_t entry, uint32_t side);
void code_entry_sequence3(ContextPointer context, uint32_t entry, uint32_t side);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1073C8, game::hud::place_entry_label> hud_place_entry_label{};
inline constexpr GameFunction<0x0C10802C, game::hud::draw_entry_character> hud_draw_entry_character{};
inline constexpr GameFunction<0x0C1081B4, game::hud::code_entry_sequence0> hud_code_entry_sequence0{};
inline constexpr GameFunction<0x0C10825E, game::hud::code_entry_sequence1> hud_code_entry_sequence1{};
inline constexpr GameFunction<0x0C108330, game::hud::code_entry_sequence3> hud_code_entry_sequence3{};
}  // namespace vs2::game::call

// competition_frame.cpp
namespace vs2::game::hud {
void competition_screen_frame(uint32_t screen, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C108774, game::hud::competition_screen_frame> hud_competition_screen_frame{};
}  // namespace vs2::game::call

// competition_groups.cpp
namespace vs2::game::hud {
void competition_setup_entry_order(uint32_t competition, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1087CC, game::hud::competition_setup_entry_order> competition_setup_entry_order{};
}  // namespace vs2::game::call

// contest.cpp
namespace vs2::game::hud {
int32_t play_contest(ContextPointer context, uint32_t owner, uint32_t a, uint32_t b);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10952E, game::hud::play_contest> match_resolve_contest{};
}  // namespace vs2::game::call

// digit_rows.cpp
namespace vs2::game::hud {
void draw_state_row(ContextPointer context, uint32_t owner, int32_t timer);
void draw_owner_row(ContextPointer context, uint32_t owner, uint32_t rowArgument);
void place_glyph(uint32_t x, uint32_t y, uint32_t code, uint32_t part);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10931C, game::hud::draw_state_row> hud_draw_state_row{};
inline constexpr GameFunction<0x0C109468, game::hud::draw_owner_row> hud_draw_owner_row{};
inline constexpr GameFunction<0x0C10976C, game::hud::place_glyph> hud_place_glyph{};
}  // namespace vs2::game::call

// display.cpp
namespace vs2::game::hud {
void display_apply_clock(uint32_t recordAddress, uint32_t clockWord);
int32_t display_reset(uint32_t recordAddress);
void display_read_clock(uint32_t recordAddress);
void clear_fields(uint32_t recordAddress);
int32_t display_state_step(uint32_t recordAddress);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09311C, game::hud::display_apply_clock> hud_display_apply_clock{};
inline constexpr GameFunction<0x0C093294, game::hud::display_reset> hud_display_reset{};
inline constexpr GameFunction<0x0C0932AC, game::hud::display_read_clock> hud_display_read_clock{};
inline constexpr GameFunction<0x0C093476, game::hud::clear_fields> hud_clear_fields{};
inline constexpr GameFunction<0x0C093C18, game::hud::display_state_step> hud_display_state_step{};
}  // namespace vs2::game::call

// display_state_entry.cpp
namespace vs2::game::hud {
void jump_to_hud_display_state_step(uint32_t display);
void util_clear_state_word(uint32_t record);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092FCC, game::hud::jump_to_hud_display_state_step> hud_display_state_step_thunk{};
inline constexpr GameFunction<0x0C092FD0, game::hud::util_clear_state_word> util_clear_state_word{};
}  // namespace vs2::game::call

// glyph_cluster.cpp
namespace vs2::game::hud {
void glyph_cluster(uint32_t x, uint32_t y, uint32_t type);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1097A8, game::hud::glyph_cluster> hud_draw_glyph_cluster{};
}  // namespace vs2::game::call

// goal_banners.cpp
namespace vs2::game::hud {
void show_vgoal_text();
void show_ggoal_text();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E9A62, game::hud::show_vgoal_text> hud_show_vgoal_text{};
inline constexpr GameFunction<0x0C0E9A90, game::hud::show_ggoal_text> hud_show_ggoal_text{};
}  // namespace vs2::game::call

// group_standings_panel.cpp
namespace vs2::game::hud {
void draw_group_standings(uint32_t record, int32_t group, int32_t progress, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08B850, game::hud::draw_group_standings> hud_draw_group_standings{};
}  // namespace vs2::game::call

// head_to_head_results.cpp
namespace vs2::game::hud {
void record_head_to_head_score(uint32_t record, uint32_t goalsA, uint32_t goalsB, ContextPointer context);
void record_head_to_head_outcome(uint32_t record, uint32_t outcome);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0835C6, game::hud::record_head_to_head_score> hud_copy_record_bytes_pair{};
inline constexpr GameFunction<0x0C083708, game::hud::record_head_to_head_outcome> hud_copy_record_halfwords_pair{};
}  // namespace vs2::game::call

// hud_calls.cpp
namespace vs2::game::hud {
void show_player_banner_pair(ContextPointer context);
void reset_banners();
void place_record_sprite(uint32_t record);
void draw_team_scores();
void place_default_sprite();
int32_t entry_needs_display(ContextPointer context, uint32_t entry, uint32_t side);
void release_slot_a();
void release_slots_b();
void release_slots_c();
void release_slots_d();
void banner_load_a(uint32_t index);
void banner_load_b(uint32_t banner, uint32_t dataA, uint32_t dataB);
void banner_load_pair(uint32_t first, uint32_t second);
void load_assets();
void load_banner_set(uint32_t set, ContextPointer context);
void banner_release_all();
void load_fixed_entry();
void release_fixed_entry();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09A99C, game::hud::show_player_banner_pair> hud_show_player_banner_pair{};
inline constexpr GameFunction<0x0C09A9AA, game::hud::reset_banners> hud_reset_banners{};
inline constexpr GameFunction<0x0C09C738, game::hud::place_record_sprite> hud_place_record_sprite{};
inline constexpr GameFunction<0x0C0AD314, game::hud::draw_team_scores> hud_draw_team_scores{};
inline constexpr GameFunction<0x0C0EADE2, game::hud::place_default_sprite> hud_place_default_sprite{};
inline constexpr GameFunction<0x0C1082DC, game::hud::entry_needs_display> hud_entry_needs_display{};
inline constexpr GameFunction<0x0C1160D4, game::hud::release_slot_a> hud_release_banner_slot_0x90{};
inline constexpr GameFunction<0x0C116100, game::hud::release_slots_b> hud_release_banner_slots_0x94_0x98{};
inline constexpr GameFunction<0x0C11614C, game::hud::release_slots_c> hud_free_asset_entries_0xb0_0xb4{};
inline constexpr GameFunction<0x0C116178, game::hud::release_slots_d> hud_release_banner_slots_0x9c_0xa0{};
inline constexpr GameFunction<0x0C1161E4, game::hud::banner_load_a> hud_banner_load_slot_0x90{};
inline constexpr GameFunction<0x0C11624A, game::hud::banner_load_b> hud_banner_load_slots_0x94_0x98{};
inline constexpr GameFunction<0x0C116620, game::hud::banner_load_pair> hud_banner_load_pair{};
inline constexpr GameFunction<0x0C1166B8, game::hud::load_assets> hud_load_assets{};
inline constexpr GameFunction<0x0C1168E8, game::hud::load_banner_set> hud_load_banner_set{};
inline constexpr GameFunction<0x0C11696C, game::hud::banner_release_all> hud_banner_release_all{};
inline constexpr GameFunction<0x0C11697E, game::hud::load_fixed_entry> hud_load_fixed_entry{};
inline constexpr GameFunction<0x0C1169E0, game::hud::release_fixed_entry> hud_release_fixed_entry{};
}  // namespace vs2::game::call

// initials_entry.cpp
namespace vs2::game::hud {
void slot_table_fill(uint32_t table, uint8_t slot, ContextPointer context);
void draw_slot_counter_rows(uint32_t table);
uint32_t slot_draw_step(uint32_t table, uint8_t slot);
void draw_time_counter(int32_t time);
void slot_copy_dispatch(uint32_t table, uint8_t slot, ContextPointer context);
void slot_marker_draw(uint32_t table, uint8_t slot, ContextPointer context);
void slot_sprite_rebuild(uint32_t table, uint8_t visible);
uint32_t slot_sprite_update(uint32_t table, uint8_t slot, ContextPointer context);
uint32_t slot_sprite_index(uint32_t table);
void slot_sprite_draw_by_flags(uint32_t table);
void slot_copy_default(uint32_t table);
void slot_copy_by_index(uint32_t table, uint8_t index);
void sprite_alloc_from_table(uint8_t x, uint8_t y, uint8_t team);
void slot_sprite_alloc_rows(uint32_t x, uint32_t y, uint32_t characters);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AB0B0, game::hud::slot_table_fill> match_slot_table_fill{};
inline constexpr GameFunction<0x0C0AB200, game::hud::draw_slot_counter_rows> hud_draw_slot_counter_rows{};
inline constexpr GameFunction<0x0C0AB364, game::hud::slot_draw_step> match_slot_draw_step{};
inline constexpr GameFunction<0x0C0AB3A4, game::hud::draw_time_counter> hud_draw_time_counter{};
inline constexpr GameFunction<0x0C0AB404, game::hud::slot_copy_dispatch> match_slot_copy_dispatch{};
inline constexpr GameFunction<0x0C0AB548, game::hud::slot_marker_draw> match_slot_marker_draw{};
inline constexpr GameFunction<0x0C0AB696, game::hud::slot_sprite_rebuild> hud_slot_sprite_rebuild{};
inline constexpr GameFunction<0x0C0AB798, game::hud::slot_sprite_update> hud_slot_sprite_update{};
inline constexpr GameFunction<0x0C0AB866, game::hud::slot_sprite_index> hud_slot_sprite_index_helper{};
inline constexpr GameFunction<0x0C0AB8C2, game::hud::slot_sprite_draw_by_flags> hud_slot_sprite_draw_by_flags{};
inline constexpr GameFunction<0x0C0AB93E, game::hud::slot_copy_default> mem_copy_words_then_low_bytes_thunk{};
inline constexpr GameFunction<0x0C0AB94C, game::hud::slot_copy_by_index> match_slot_copy_by_index{};
inline constexpr GameFunction<0x0C0AB96A, game::hud::sprite_alloc_from_table> hud_sprite_alloc_from_table{};
inline constexpr GameFunction<0x0C0AB9F2, game::hud::slot_sprite_alloc_rows> hud_slot_sprite_alloc_rows{};
}  // namespace vs2::game::call

// kind_sprites.cpp
namespace vs2::game::hud {
void draw_kind_sprite_21103(int32_t kind, float y, float value);
void draw_kind_sprite_21826(int32_t kind, float y, float value);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10DFA8, game::hud::draw_kind_sprite_21103> hud_draw_kind_sprite_21103{};
inline constexpr GameFunction<0x0C10E06E, game::hud::draw_kind_sprite_21826> hud_draw_kind_sprite_21826{};
}  // namespace vs2::game::call

// level_meter.cpp
namespace vs2::game::hud {
void update_level_meter(ContextPointer context);
void refresh_level_meter(ContextPointer context);
void show_level_meter(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CD810, game::hud::update_level_meter> hud_update_level_meter{};
inline constexpr GameFunction<0x0C0CD8D8, game::hud::refresh_level_meter> hud_refresh_level_meter{};
inline constexpr GameFunction<0x0C0CD92E, game::hud::show_level_meter> hud_show_level_meter{};
}  // namespace vs2::game::call

// level_meter_clear.cpp
namespace vs2::game::hud {
void clear_level_meter(uint32_t x, uint32_t y, uint32_t step);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CD9B2, game::hud::clear_level_meter> hud_clear_level_meter{};
}  // namespace vs2::game::call

// level_meter_draw.cpp
namespace vs2::game::hud {
void level_meter_sound_cue();
void draw_level_meter(uint32_t x, uint32_t y, uint32_t step);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CD86A, game::hud::level_meter_sound_cue> hud_level_meter_sound_cue{};
inline constexpr GameFunction<0x0C0CD96C, game::hud::draw_level_meter> hud_refresh_level_meter_entry_plus_148_bytes{};
}  // namespace vs2::game::call

// list_window.cpp
namespace vs2::game::hud {
void open_list_window(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
void close_list_window();
void draw_list_header(uint32_t row);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED0B2, game::hud::open_list_window> hud_open_list_window{};
inline constexpr GameFunction<0x0C0ED0E2, game::hud::close_list_window> hud_close_list_window{};
inline constexpr GameFunction<0x0C11A9B8, game::hud::draw_list_header> hud_draw_list_header{};
}  // namespace vs2::game::call

// main_draw.cpp
namespace vs2::game::hud {
void draw_main(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08C874, game::hud::draw_main> hud_draw_main{};
}  // namespace vs2::game::call

// marker_slot.cpp
namespace vs2::game::hud {
uint32_t draw_marker_by_slot(uint32_t side, uint32_t slot, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1076EE, game::hud::draw_marker_by_slot> hud_draw_marker_by_slot{};
}  // namespace vs2::game::call

// markers.cpp
namespace vs2::game::hud {
void draw_marker_a(ContextPointer context);
void draw_marker_b(ContextPointer context);
void draw_marker_c(ContextPointer context);
uint32_t place_blend_sprite(uint32_t layer, uint32_t x, uint32_t y, int32_t frame);
uint32_t draw_sprite_at(uint32_t record);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08C760, game::hud::draw_marker_a> hud_marker_first_pair{};
inline constexpr GameFunction<0x0C08C792, game::hud::draw_marker_b> hud_marker_second_pair{};
inline constexpr GameFunction<0x0C08C7D2, game::hud::draw_marker_c> hud_marker_third_pair{};
inline constexpr GameFunction<0x0C09C6FC, game::hud::draw_sprite_at> hud_alloc_blend_sprite{};
}  // namespace vs2::game::call

// match_info.cpp
namespace vs2::game::hud {
void draw_goal_points_panel(int32_t points, int32_t marks, ContextPointer context);
void draw_match_info(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8EAC, game::hud::draw_goal_points_panel> hud_draw_goal_points_panel{};
inline constexpr GameFunction<0x0C0E928C, game::hud::draw_match_info> hud_draw_match_info{};
}  // namespace vs2::game::call

// match_setup_screen.cpp
namespace vs2::game::hud {
uint32_t match_setup_screen(uint32_t record, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C081DE8, game::hud::match_setup_screen> hud_match_setup_screen{};
}  // namespace vs2::game::call

// messages.cpp
namespace vs2::game::hud {
void show_message_6514(ContextPointer context);
void show_message_63e5(ContextPointer context);
void show_message_64b3(ContextPointer context);
void show_message_6449(ContextPointer context);
void show_object_message(ContextPointer context, uint32_t object);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F9F14, game::hud::show_message_6514> hud_show_msg_6514{};
inline constexpr GameFunction<0x0C0FAB10, game::hud::show_message_63e5> hud_show_msg_63e5{};
inline constexpr GameFunction<0x0C0FAFEC, game::hud::show_message_64b3> hud_show_msg_64b3{};
inline constexpr GameFunction<0x0C0FB810, game::hud::show_message_6449> hud_show_msg_6449{};
inline constexpr GameFunction<0x0C0FBE14, game::hud::show_object_message> hud_show_object_message{};
}  // namespace vs2::game::call

// meter_select.cpp
namespace vs2::game::hud {
void meter_select_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1086EE, game::hud::meter_select_step> hud_meter_select_step{};
}  // namespace vs2::game::call

// meter_sprites.cpp
namespace vs2::game::hud {
void match_draw_meter_sprites(uint32_t half, uint32_t labels);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C110ADC, game::hud::match_draw_meter_sprites> match_draw_meter_sprites{};
}  // namespace vs2::game::call

// mode_options.cpp
namespace vs2::game::hud {
int32_t option_prompt_shown(ContextPointer context);
void draw_options_panel();
void draw_option_marker(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EBB76, game::hud::option_prompt_shown> hud_option_prompt_shown{};
inline constexpr GameFunction<0x0C0EBBB4, game::hud::draw_options_panel> hud_draw_options_panel{};
inline constexpr GameFunction<0x0C0EBDD8, game::hud::draw_option_marker> hud_draw_option_marker{};
}  // namespace vs2::game::call

// model_blend_state.cpp
namespace vs2::game::hud {
void set_model_blend_and_mask(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08C834, game::hud::set_model_blend_and_mask> hud_set_blend_and_mask_flush{};
}  // namespace vs2::game::call

// model_ring.cpp
namespace vs2::game::hud {
void draw_model_ring(uint32_t ring, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C084B8C, game::hud::draw_model_ring> hud_draw_model_ring{};
}  // namespace vs2::game::call

// name_char.cpp
namespace vs2::game::hud {
void set_name_char(uint32_t table, uint32_t slot);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C107966, game::hud::set_name_char> hud_set_name_char{};
}  // namespace vs2::game::call

// name_entry.cpp
namespace vs2::game::hud {
uint32_t draw_name_tag(uint32_t code, uint32_t sideArgument, ContextPointer context);
void name_entry_setup(uint32_t table, ContextPointer context);
void code_flags(uint32_t table, uint32_t enabled, uint32_t bits, uint32_t side, uint32_t otherSide,
                ContextPointer context);
void entry_update(uint32_t table, uint32_t side, ContextPointer context);
void name_entry_frame(uint32_t table, ContextPointer context);
void name_entry_auto_side(uint32_t table, ContextPointer context);
int32_t grid_cursor_step(uint32_t table, uint32_t side, uint32_t sound, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1074F2, game::hud::draw_name_tag> hud_draw_name_tag{};
inline constexpr GameFunction<0x0C1077B8, game::hud::name_entry_setup> hud_name_entry_setup{};
inline constexpr GameFunction<0x0C1079C0, game::hud::code_flags> hud_name_entry_code_flags{};
inline constexpr GameFunction<0x0C107B46, game::hud::entry_update> hud_name_entry_update{};
inline constexpr GameFunction<0x0C107CEC, game::hud::name_entry_frame> hud_name_entry_frame{};
inline constexpr GameFunction<0x0C107F22, game::hud::name_entry_auto_side> hud_name_entry_auto_side{};
inline constexpr GameFunction<0x0C1083B8, game::hud::grid_cursor_step> hud_name_grid_cursor_step{};
}  // namespace vs2::game::call

// name_table.cpp
namespace vs2::game::hud {
void clear_name_table(uint32_t tableAddress);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10774E, game::hud::clear_name_table> hud_clear_name_table{};
}  // namespace vs2::game::call

// number_models.cpp
namespace vs2::game::hud {
void show_number_2d(int32_t value, int32_t layout, int32_t axis, uint32_t digitModels, float spacing);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FA66E, game::hud::show_number_2d> hud_show_number_2d{};
}  // namespace vs2::game::call

// number_text.cpp
namespace vs2::game::hud {
int32_t draw_number_row(uint32_t options, int32_t value, uint32_t digits, uint32_t layerArgument, int8_t startX,
                        uint8_t y, uint32_t frame);
void draw_centred_number(int32_t value, uint32_t x, uint32_t y);
void place_text_sprite(uint32_t x, uint32_t y, uint32_t code, uint32_t layer);
void draw_capped_count(uint32_t x, uint32_t y, uint32_t value, uint32_t b);
void draw_short_value(uint32_t x, uint32_t y, uint32_t value, uint32_t b);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8BF2, game::hud::draw_number_row> hud_draw_number_row{};
inline constexpr GameFunction<0x0C0EAB2C, game::hud::draw_centred_number> hud_draw_centred_number{};
inline constexpr GameFunction<0x0C0EB5E0, game::hud::place_text_sprite> hud_place_text_sprite{};
inline constexpr GameFunction<0x0C0EBE7A, game::hud::draw_capped_count> hud_draw_capped_count{};
inline constexpr GameFunction<0x0C0EBEE4, game::hud::draw_short_value> hud_draw_short_value{};
}  // namespace vs2::game::call

// options_rows_entry.cpp
namespace vs2::game::hud {
void options_rows_draw(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10E144, game::hud::options_rows_draw> hud_options_rows_draw{};
}  // namespace vs2::game::call

// overlay_update.cpp
namespace vs2::game::hud {
void overlay_update(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11397E, game::hud::overlay_update> hud_overlay_update{};
}  // namespace vs2::game::call

// panel_cells_draw.cpp
namespace vs2::game::hud {
void draw_panel_cells(uint32_t selectedRow);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10F5E4, game::hud::draw_panel_cells> hud_draw_panel_cells{};
}  // namespace vs2::game::call

// panel_slot_states.cpp
namespace vs2::game::hud {
void panel_slot_state_update(ContextPointer context, uint32_t panel);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09AC76, game::hud::panel_slot_state_update> hud_panel_slot_state_update{};
}  // namespace vs2::game::call

// panel_sparkles.cpp
namespace vs2::game::hud {
void panel_random_sparkle(uint32_t, uint32_t side_word, uint32_t key_word, uint32_t first_word, uint8_t second,
                          ContextPointer context);
uint32_t panel_sparkle_spawn(uint32_t panel, uint32_t side_word, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09C2DC, game::hud::panel_random_sparkle> hud_panel_random_sparkle{};
inline constexpr GameFunction<0x0C09C424, game::hud::panel_sparkle_spawn> hud_panel_sparkle_spawn{};
}  // namespace vs2::game::call

// panel_update.cpp
namespace vs2::game::hud {
void panel_clear_slots(uint32_t panel);
void panel_update(uint32_t panel);
void panel_update_meter(uint32_t panel_address);
void panel_place_sprites(ContextPointer context, uint32_t panel_address);
void panel_start(ContextPointer context, uint32_t panel_address);
void panel_redraw_slots(uint32_t panel_address);
void panel_reset_meters(ContextPointer context, uint32_t panel_address);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09AA56, game::hud::panel_clear_slots> hud_panel_clear_slots{};
inline constexpr GameFunction<0x0C09AACE, game::hud::panel_update> hud_update_panel{};
inline constexpr GameFunction<0x0C09AAF8, game::hud::panel_update_meter> hud_panel_update_meter{};
inline constexpr GameFunction<0x0C09AD32, game::hud::panel_place_sprites> hud_panel_place_sprites{};
inline constexpr GameFunction<0x0C09ADE6, game::hud::panel_start> hud_panel_start{};
inline constexpr GameFunction<0x0C09B0C4, game::hud::panel_redraw_slots> hud_panel_redraw_slots{};
inline constexpr GameFunction<0x0C09C228, game::hud::panel_reset_meters> hud_panel_reset_meters{};
}  // namespace vs2::game::call

// player_card.cpp
namespace vs2::game::hud {
void upload_card_palettes(ContextPointer context, uint32_t card);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FCEA8, game::hud::upload_card_palettes> hud_upload_card_palettes{};
}  // namespace vs2::game::call

// player_panels.cpp
namespace vs2::game::hud {
void draw_player_info(ContextPointer context, uint32_t panel);
void hide_slot_rect(uint32_t /*unused*/, uint32_t slotArgument, uint32_t layerArgument);
void draw_slot_gauge(ContextPointer context);
void draw_side_panels(ContextPointer context, uint32_t panel);
void draw_bar_layout(ContextPointer context, uint32_t panel);
int32_t cell_blink_on();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09AB54, game::hud::draw_player_info> hud_draw_player_info{};
inline constexpr GameFunction<0x0C09AF72, game::hud::hide_slot_rect> hud_hide_slot_rect{};
inline constexpr GameFunction<0x0C09B01C, game::hud::draw_slot_gauge> hud_draw_slot_gauge{};
inline constexpr GameFunction<0x0C09B11C, game::hud::draw_side_panels> hud_draw_side_panels{};
inline constexpr GameFunction<0x0C09C0AA, game::hud::draw_bar_layout> hud_draw_bar_layout{};
inline constexpr GameFunction<0x0C09C1F0, game::hud::cell_blink_on> hud_cell_blink_on{};
}  // namespace vs2::game::call

// player_pulse_scale.cpp
namespace vs2::game::hud {
void draw_player_pulsing(uint32_t player, uint32_t side);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08CE3E, game::hud::draw_player_pulsing> model_draw_player_pulsing{};
}  // namespace vs2::game::call

// player_sound_cue.cpp
namespace vs2::game::hud {
void play_slot_sound_cue(uint32_t record, uint32_t slot, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C107A9A, game::hud::play_slot_sound_cue> hud_play_se_command_pair{};
}  // namespace vs2::game::call

// point_marker_project.cpp
namespace vs2::game::hud {
void project_point_marker(ContextPointer context, uint32_t marker, uint32_t tag, uint32_t view, float scale,
                          float focal, float x, float y, float z, float extra);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0932F2, game::hud::project_point_marker> hud_project_point_marker{};
}  // namespace vs2::game::call

// power_gauge.cpp
namespace vs2::game::hud {
void reset_power_gauge(ContextPointer context);
void set_gauge_value(int32_t owner, int32_t kind, uint32_t value, uint32_t frames);
void draw_power_gauge(float level);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08E41C, game::hud::reset_power_gauge> hud_reset_power_gauge{};
inline constexpr GameFunction<0x0C08E58C, game::hud::set_gauge_value> hud_set_gauge_value{};
inline constexpr GameFunction<0x0C08E608, game::hud::draw_power_gauge> hud_draw_power_gauge{};
}  // namespace vs2::game::call

// projected_slot_models.cpp
namespace vs2::game::hud {
void draw_projected_slot_models(uint32_t slot, uint32_t view, float focal, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08D5E4, game::hud::draw_projected_slot_models> hud_draw_projected_slot_models{};
}  // namespace vs2::game::call

// ranking_rows_shift.cpp
namespace vs2::game::hud {
void shift_ranking_rows();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A6D8, game::hud::shift_ranking_rows> hud_copy_blocks_148_620{};
}  // namespace vs2::game::call

// record_defaults.cpp
namespace vs2::game::hud {
void record_set_default_fields(uint32_t record);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0932C6, game::hud::record_set_default_fields> hud_record_set_default_fields{};
}  // namespace vs2::game::call

// results_cells.cpp
namespace vs2::game::hud {
void draw_results_cell(uint32_t table, int32_t index, uint32_t shown, uint32_t block);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A76E, game::hud::draw_results_cell> hud_draw_results_cell{};
}  // namespace vs2::game::call

// results_page.cpp
namespace vs2::game::hud {
void draw_results_page(uint32_t page, int32_t frame);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A48A, game::hud::draw_results_page> hud_draw_results_page{};
}  // namespace vs2::game::call

// row_frame_sprites.cpp
namespace vs2::game::hud {
void match_draw_sprite_160(uint32_t row);
void match_draw_sprite_scaled(uint32_t row);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11A624, game::hud::match_draw_sprite_160> match_draw_sprite_160{};
inline constexpr GameFunction<0x0C11A82C, game::hud::match_draw_sprite_scaled> match_draw_sprite_scaled{};
}  // namespace vs2::game::call

// session_team_record.cpp
namespace vs2::game::hud {
uint32_t session_team_record(uint32_t record, ContextPointer context);
void draw_number_3_digits(int32_t value, float x, float y, float z);
void draw_number_2_digits(int32_t value, float x, float y, float z);
void draw_opponent_row(int32_t row, int32_t teamCode, int32_t goalsFor, int32_t goalsAgainst, int32_t result);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C082F28, game::hud::session_team_record> hud_session_team_record{};
inline constexpr GameFunction<0x0C0841D4, game::hud::draw_number_3_digits> hud_draw_number_3_digits{};
inline constexpr GameFunction<0x0C0842B2, game::hud::draw_number_2_digits> hud_draw_number_2_digits{};
inline constexpr GameFunction<0x0C084358, game::hud::draw_opponent_row> hud_draw_opponent_row{};
}  // namespace vs2::game::call

// setting_panel.cpp
namespace vs2::game::hud {
void draw_setting_row_entry(uint32_t /*unused*/, uint32_t column, uint32_t row, float x, float y, float z);
void draw_setting_panel_frame(ContextPointer context);
int32_t setting_panel_input(ContextPointer context, uint32_t player);
void setting_panel_draw(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ECC18, game::hud::draw_setting_row_entry> hud_draw_setting_row_entry{};
inline constexpr GameFunction<0x0C1133CC, game::hud::draw_setting_panel_frame> hud_draw_setting_panel_frame{};
inline constexpr GameFunction<0x0C11368C, game::hud::setting_panel_input> hud_setting_panel_input{};
inline constexpr GameFunction<0x0C1137E4, game::hud::setting_panel_draw> hud_setting_panel_draw{};
}  // namespace vs2::game::call

// side_card_pieces.cpp
namespace vs2::game::hud {
void draw_side_card_pieces_full(uint32_t side);
void draw_side_card_pieces(uint32_t side);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EA8A2, game::hud::draw_side_card_pieces_full> hud_draw_side_card_pieces_full{};
inline constexpr GameFunction<0x0C0EA8CC, game::hud::draw_side_card_pieces> hud_draw_side_card_pieces{};
}  // namespace vs2::game::call

// side_count.cpp
namespace vs2::game::hud {
uint32_t draw_side_count(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EADFA, game::hud::draw_side_count> hud_draw_side_count{};
}  // namespace vs2::game::call

// side_drawers.cpp
namespace vs2::game::hud {
void draw_side_slot(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t kindArgument);
void draw_slot_cell_sprites(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t layerArgument,
                            uint32_t firstArgument, uint8_t second);
void slide_panel_slots(ContextPointer context, uint32_t panel);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09B67C, game::hud::draw_side_slot> hud_draw_side_slot{};
inline constexpr GameFunction<0x0C09B8F2, game::hud::draw_slot_cell_sprites> hud_draw_slot_cell_sprites{};
inline constexpr GameFunction<0x0C09BFD4, game::hud::slide_panel_slots> hud_slide_panel_slots{};
}  // namespace vs2::game::call

// side_markers.cpp
namespace vs2::game::hud {
uint32_t draw_marker_pair(uint32_t side, uint32_t first, uint32_t firstColumn, uint32_t second, uint32_t secondColumn);
void draw_side_marker(ContextPointer context, uint32_t level, uint32_t sideArgument, uint32_t layerArgument);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09B3B4, game::hud::draw_marker_pair> hud_draw_marker_pair{};
inline constexpr GameFunction<0x0C09B4A8, game::hud::draw_side_marker> hud_draw_side_marker{};
}  // namespace vs2::game::call

// side_menu.cpp
namespace vs2::game::hud {
void draw_team_cell_row(ContextPointer context, uint32_t record, int32_t cellBase, uint32_t row, uint32_t column,
                        uint32_t topRow);
int32_t draw_side_menu_rows(ContextPointer context, uint32_t record);
void rank_three_stat_columns(uint32_t record);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0896C0, game::hud::draw_team_cell_row> hud_draw_team_cell_row{};
inline constexpr GameFunction<0x0C08A440, game::hud::draw_side_menu_rows> hud_draw_side_menu_rows{};
inline constexpr GameFunction<0x0C08B040, game::hud::rank_three_stat_columns> hud_rank_three_stat_columns{};
}  // namespace vs2::game::call

// side_rows.cpp
namespace vs2::game::hud {
void draw_side_row(ContextPointer context, uint32_t x, uint32_t y, uint32_t side, uint32_t style);
void draw_side_rows(uint32_t x, uint32_t firstY, uint32_t secondY);
void draw_side_rows_styled(uint32_t x, uint32_t firstY, uint32_t secondY, uint32_t style);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E9556, game::hud::draw_side_row> hud_draw_side_row{};
inline constexpr GameFunction<0x0C0E97CA, game::hud::draw_side_rows> hud_draw_side_rows{};
inline constexpr GameFunction<0x0C0E97EE, game::hud::draw_side_rows_styled> hud_draw_side_rows_styled{};
}  // namespace vs2::game::call

// signed_number.cpp
namespace vs2::game::hud {
void draw_signed_number(int32_t value, uint32_t showSign, float x, float y);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C083FC2, game::hud::draw_signed_number> hud_draw_sprite_grid_div{};
}  // namespace vs2::game::call

// slot_cursor.cpp
namespace vs2::game::hud {
void slot_cursor_sync(uint32_t cursor, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C108B8C, game::hud::slot_cursor_sync> hud_slot_cursor_sync{};
}  // namespace vs2::game::call

// slot_models.cpp
namespace vs2::game::hud {
void draw_slot_models_scaled(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08CF2A, game::hud::draw_slot_models_scaled> hud_draw_slot_models_scaled{};
}  // namespace vs2::game::call

// slot_ring_models.cpp
namespace vs2::game::hud {
void draw_slot_and_ring_models(float focal, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08DEEC, game::hud::draw_slot_and_ring_models> hud_draw_slot_and_ring_models{};
}  // namespace vs2::game::call

// slot_slide_in.cpp
namespace vs2::game::hud {
void place_team_stats_slot(ContextPointer context);
void place_slot_for_mode(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EB0FC, game::hud::place_team_stats_slot> hud_place_team_stats_slot{};
inline constexpr GameFunction<0x0C0EC074, game::hud::place_slot_for_mode> hud_place_slot_for_mode{};
}  // namespace vs2::game::call

// sprite_draw.cpp
namespace vs2::game::hud {
void draw_sprite_alpha(uint32_t asset, float x, float y, float scale_x, float scale_y, float z, float alpha);
void draw_unit_sprite(uint32_t asset, float x, float y, float z);
void draw_sprite_scaled(uint32_t asset, float x, float y, float z, float alpha);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ECE54, game::hud::draw_sprite_alpha> hud_draw_sprite_alpha{};
inline constexpr GameFunction<0x0C0ED110, game::hud::draw_unit_sprite> hud_draw_unit_sprite{};
inline constexpr GameFunction<0x0C0ED124, game::hud::draw_sprite_scaled> hud_draw_sprite_scaled{};
}  // namespace vs2::game::call

// sprite_draw_fixed_word.cpp
namespace vs2::game::hud {
void draw_sprite_alpha_fixed_word(uint32_t asset, float x, float y, float scale_x, float scale_y, float z, float alpha);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED028, game::hud::draw_sprite_alpha_fixed_word> hud_fill_asset_info_33797{};
}  // namespace vs2::game::call

// sprite_frames.cpp
namespace vs2::game::hud {
void draw_tile_grid(float z);
void draw_top_strip(float z);
void draw_bordered_panel(uint32_t centre, uint32_t edge, float border, float x, float y, float width, float height,
                         float alpha, float z);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED1B6, game::hud::draw_tile_grid> hud_draw_tile_grid{};
inline constexpr GameFunction<0x0C0ED294, game::hud::draw_top_strip> hud_draw_top_strip{};
inline constexpr GameFunction<0x0C0ED2E0, game::hud::draw_bordered_panel> hud_draw_bordered_panel{};
}  // namespace vs2::game::call

// sprite_layer_cells.cpp
namespace vs2::game::hud {
void cell_position_stub();
void cell_position_stub();
void free_layer_cell(uint32_t slot);
void free_slot_cell(uint32_t slot);
void show_layer_cell(uint32_t slot, uint32_t show);
void show_slot_cell(uint32_t slot, uint32_t show);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08C54C, game::hud::cell_position_stub> hud_sprite_noop_return_layer{};
inline constexpr GameFunction<0x0C08C550, game::hud::cell_position_stub> hud_sprite_noop_return_slot{};
inline constexpr GameFunction<0x0C08C554, game::hud::free_layer_cell> hud_sprite_layer_free_rect{};
inline constexpr GameFunction<0x0C08C58A, game::hud::free_slot_cell> hud_sprite_layer_free_rect_slot{};
inline constexpr GameFunction<0x0C08C646, game::hud::show_layer_cell> hud_sprite_layer_alloc_slot{};
inline constexpr GameFunction<0x0C08C6EA, game::hud::show_slot_cell> hud_sprite_layer_alloc_pair{};
}  // namespace vs2::game::call

// sprite_rows.cpp
namespace vs2::game::hud {
void hud_draw_sprite_rows();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F3F4, game::hud::hud_draw_sprite_rows> hud_draw_sprite_17866_rows{};
}  // namespace vs2::game::call

// stat_panel_rows.cpp
namespace vs2::game::hud {
void decode_signed_bitfield_row(ContextPointer context, uint32_t /*unused (r4)*/, uint32_t record);
uint32_t stat_panel_marks_differ(uint32_t record);
void fill_asset_info_fields(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha);
void fill_asset_info_band(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha,
                          float first, float last);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08BE68, game::hud::decode_signed_bitfield_row> hud_decode_signed_bitfield_row{};
inline constexpr GameFunction<0x0C08BFA4, game::hud::stat_panel_marks_differ> hud_stat_panel_offset_check{};
inline constexpr GameFunction<0x0C0ECEE0, game::hud::fill_asset_info_fields> hud_fill_asset_info_fields{};
inline constexpr GameFunction<0x0C0ECF84, game::hud::fill_asset_info_band> hud_fill_asset_info_fields_pair{};
}  // namespace vs2::game::call

// stat_rows.cpp
namespace vs2::game::hud {
void draw_table_corners(ContextPointer context, uint32_t modeArgument);
void draw_table_heading(uint32_t first);
void draw_team_row(uint32_t team, uint32_t first);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CC788, game::hud::draw_table_corners> hud_table_draw_corners{};
inline constexpr GameFunction<0x0C0CC90E, game::hud::draw_table_heading> hud_table_draw_heading{};
inline constexpr GameFunction<0x0C0CC98C, game::hud::draw_team_row> hud_table_draw_row{};
}  // namespace vs2::game::call

// stats_panels.cpp
namespace vs2::game::hud {
void free_layer_26(uint32_t layer);
void draw_numbered_panel(uint32_t panel);
void draw_stats_panels(uint32_t kind);
uint32_t alloc_sprite_from_table(uint32_t x, uint32_t y, uint32_t index);
void draw_side_panel(uint32_t side, uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8D92, game::hud::free_layer_26> sprite_layer_free_at_position_26_thunk{};
inline constexpr GameFunction<0x0C0EB1A0, game::hud::draw_numbered_panel> hud_draw_numbered_panel{};
inline constexpr GameFunction<0x0C0EB57E, game::hud::draw_stats_panels> hud_draw_stats_panels{};
inline constexpr GameFunction<0x0C0EBF22, game::hud::alloc_sprite_from_table> hud_alloc_sprite_from_table{};
inline constexpr GameFunction<0x0C0EBF4A, game::hud::draw_side_panel> hud_draw_side_panel{};
}  // namespace vs2::game::call

// table_corners_alloc.cpp
namespace vs2::game::hud {
void table_corners_alloc();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A5E08, game::hud::table_corners_alloc> hud_table_corners_alloc{};
}  // namespace vs2::game::call

// table_script.cpp
namespace vs2::game::hud {
void table_script_step(uint32_t frame);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CC81A, game::hud::table_script_step> hud_table_script_step{};
}  // namespace vs2::game::call

// team_ratings.cpp
namespace vs2::game::hud {
int32_t row_rating(int32_t row, uint32_t side);
int32_t compute_level(int32_t level, int32_t side);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CD338, game::hud::row_rating> hud_team_row_rating{};
inline constexpr GameFunction<0x0C0CD5DE, game::hud::compute_level> hud_compute_meter_level{};
}  // namespace vs2::game::call

// timer_scoreboard.cpp
namespace vs2::game::hud {
void show_timer(uint32_t digits, uint32_t vertical, float first, float second, float third, ContextPointer context);
void update_scoreboard(ContextPointer context);
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FA70E, game::hud::show_timer> hud_show_timer{};
inline constexpr GameFunction<0x0C0FA87A, game::hud::update_scoreboard> hud_update_scoreboard{};
}  // namespace vs2::game::call

// unit_panel.cpp
namespace vs2::game::hud {
void draw_bordered_unit_panel();
}  // namespace vs2::game::hud
namespace vs2::game::call {
inline constexpr GameFunction<0x0C114058, game::hud::draw_bordered_unit_panel> hud_draw_bordered_unit_panel{};
}  // namespace vs2::game::call
