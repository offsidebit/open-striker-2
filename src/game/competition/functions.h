// Functions of src/game/competition that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// bracket_draw.cpp
namespace vs2::game::competition {
// A team of a match: who plays it ('p' = nobody at a pad) and its code.
struct TeamCell {
    int8_t mark = 0;
    int8_t team = 0;
};
}  // namespace vs2::game::competition
namespace vs2::game::competition {
void draw_bracket(uint32_t record, uint32_t cells, int32_t count, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0868B6, game::competition::draw_bracket> bracket_draw{};
}  // namespace vs2::game::call

// bracket_marker_panel.cpp
namespace vs2::game::competition {
int32_t bracket_draw_marker_panel_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08818C, game::competition::bracket_draw_marker_panel_step> bracket_draw_marker_panel{};
}  // namespace vs2::game::call

// bracket_match_panel.cpp
namespace vs2::game::competition {
int32_t bracket_match_panel_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C087A14, game::competition::bracket_match_panel_step> bracket_screen_select_panel{};
}  // namespace vs2::game::call

// bracket_path_growth.cpp
namespace vs2::game::competition {
void draw_winner_path(int32_t round, int32_t cell, int32_t frame, uint32_t layout);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0891A8, game::competition::draw_winner_path> bracket_draw_winner_path{};
}  // namespace vs2::game::call

// bracket_paths.cpp
namespace vs2::game::competition {
void draw_bracket_path(int32_t round, int32_t cell, uint32_t lit, uint32_t layout, float opacity);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C088FB8, game::competition::draw_bracket_path> bracket_draw_path{};
}  // namespace vs2::game::call

// bracket_screen.cpp
namespace vs2::game::competition {
void step_bracket_screen(uint32_t record, ContextPointer context);
int32_t run_bracket_screen(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0876D0, game::competition::step_bracket_screen> bracket_screen_step{};
inline constexpr GameFunction<0x0C087DA2, game::competition::run_bracket_screen> bracket_screen_run{};
}  // namespace vs2::game::call

// bracket_view.cpp
namespace vs2::game::competition {
void draw_bracket_screen(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C086DBC, game::competition::draw_bracket_screen> bracket_screen_draw{};
}  // namespace vs2::game::call

// competition_steps.cpp
namespace vs2::game::competition {
int32_t enter_phase_27_if_mode(ContextPointer context);
void release_match_assets();
void store_competition_player_bytes(ContextPointer context);
void start_competition_match(uint32_t record, ContextPointer context);
void start_competition_match(uint32_t record, ContextPointer context);
void store_bracket_entry(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0845BC, game::competition::enter_phase_27_if_mode> match_enter_phase_27_if_mode{};
inline constexpr GameFunction<0x0C0845E0, game::competition::release_match_assets> match_release_assets{};
inline constexpr GameFunction<0x0C084602, game::competition::store_competition_player_bytes> competition_store_player_bytes{};
inline constexpr GameFunction<0x0C084A00, game::competition::start_competition_match> competition_start_match{};
inline constexpr GameFunction<0x0C084A3C, game::competition::start_competition_match> competition_start_match_twin{};
inline constexpr GameFunction<0x0C1096D0, game::competition::store_bracket_entry> competition_store_bracket_entry{};
}  // namespace vs2::game::call

// final_cells.cpp
namespace vs2::game::competition {
int32_t final_has_team(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C087FC4, game::competition::final_has_team> competition_final_has_team{};
}  // namespace vs2::game::call

// group_cursor.cpp
namespace vs2::game::competition {
int32_t advance_group_cursor(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08AD80, game::competition::advance_group_cursor> group_advance_cursor{};
}  // namespace vs2::game::call

// group_results.cpp
namespace vs2::game::competition {
int32_t pairing_outcome(uint32_t record, uint32_t group, uint32_t first, uint32_t second);
void store_pairing_result(uint32_t record, uint32_t score, uint32_t otherScore);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C089AD4, game::competition::pairing_outcome> tournament_pairing_outcome{};
inline constexpr GameFunction<0x0C08AF46, game::competition::store_pairing_result> tournament_store_pairing_result{};
}  // namespace vs2::game::call

// group_stage.cpp
namespace vs2::game::competition {
// A match result as one side sees it (outcomes in group_stage.cpp).
struct MatchResult {
    uint8_t goalsFor, goalsAgainst, outcome;
};
void simulate_match(uint32_t first, uint32_t second, MatchResult& firstResult, MatchResult& secondResult);
void draw_groups(uint32_t record, uint32_t source, ContextPointer context);
void simulate_marked_groups(uint32_t record);
void prepare_group_match(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085368, game::competition::simulate_match> group_simulate_match{};
inline constexpr GameFunction<0x0C089506, game::competition::draw_groups> group_draw{};
inline constexpr GameFunction<0x0C0895D2, game::competition::simulate_marked_groups> group_simulate_marked{};
inline constexpr GameFunction<0x0C08AE74, game::competition::prepare_group_match> group_prepare_match{};
}  // namespace vs2::game::call

// group_table.cpp
namespace vs2::game::competition {
void draw_group_table(uint32_t record, int32_t cellBase, int32_t column, int32_t row);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C089B88, game::competition::draw_group_table> group_table_draw{};
}  // namespace vs2::game::call

// match_end_scene.cpp
namespace vs2::game::competition {
void match_kickoff_side_turn(uint32_t side);
void match_kickoff_slot_sprites(uint32_t side);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09A71C, game::competition::match_kickoff_side_turn> scene_match_kickoff_side_turn{};
inline constexpr GameFunction<0x0C09A95C, game::competition::match_kickoff_slot_sprites> engine_slot_pair_tail{};
}  // namespace vs2::game::call

// match_intro_screen.cpp
namespace vs2::game::competition {
int32_t match_intro_screen_step(uint32_t screen, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085E68, game::competition::match_intro_screen_step> match_intro_screen_step{};
}  // namespace vs2::game::call

// match_side_setup.cpp
namespace vs2::game::competition {
void match_set_up_sides(TeamCell& firstCell, TeamCell& secondCell, uint32_t swapFlag, uint32_t mode,
                        ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0855FA, game::competition::match_set_up_sides> match_set_up_sides{};
}  // namespace vs2::game::call

// match_winner_steps.cpp
namespace vs2::game::competition {
void store_winner_from_scores(uint32_t record, uint32_t first, uint32_t second);
void store_winner_from_side(uint32_t record, uint32_t side);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C087F78, game::competition::store_winner_from_scores> competition_slot_pair_step_if_flag5{};
inline constexpr GameFunction<0x0C087FA0, game::competition::store_winner_from_side> competition_slot_pair_step_flag5_arg{};
}  // namespace vs2::game::call

// model_ring_select.cpp
namespace vs2::game::competition {
int32_t model_ring_select_step(uint32_t ring, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085090, game::competition::model_ring_select_step> model_ring_select_step{};
}  // namespace vs2::game::call

// number_digits.cpp
namespace vs2::game::competition {
void draw_two_digit_number(int32_t value, float x, float y);
void draw_three_digit_number(int32_t value, float x, float y);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C080FF0, game::competition::draw_two_digit_number> competition_draw_two_digit_number{};
inline constexpr GameFunction<0x0C0860E8, game::competition::draw_three_digit_number> competition_draw_three_digit_number{};
}  // namespace vs2::game::call

// page_screen.cpp
namespace vs2::game::competition {
void opening_phase_tick(uint32_t screen, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08A298, game::competition::opening_phase_tick> screen_opening_phase_tick{};
}  // namespace vs2::game::call

// random_picks.cpp
namespace vs2::game::competition {
void pick_random_entries(uint32_t out, uint32_t source, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085D6C, game::competition::pick_random_entries> competition_pick_random_entries{};
}  // namespace vs2::game::call

// rating_screen.cpp
namespace vs2::game::competition {
int32_t draw_rating_screen(uint32_t screen, ContextPointer context);
void pick_rating_reward(uint32_t screen, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C086176, game::competition::draw_rating_screen> rating_screen_draw{};
inline constexpr GameFunction<0x0C0866A0, game::competition::pick_rating_reward> rating_screen_pick_reward{};
}  // namespace vs2::game::call

// round_results.cpp
namespace vs2::game::competition {
void store_match_winner(uint32_t record, uint32_t result);
void advance_match(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C086BE2, game::competition::store_match_winner> competition_store_match_winner{};
inline constexpr GameFunction<0x0C086CFA, game::competition::advance_match> competition_advance_match{};
}  // namespace vs2::game::call

// round_robin_pairs.cpp
namespace vs2::game::competition {
void build_league_pairs(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C081C50, game::competition::build_league_pairs> hud_draw_box_clamped{};
}  // namespace vs2::game::call

// selection_panel.cpp
namespace vs2::game::competition {
void draw_selection_panel(int32_t step);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08796C, game::competition::draw_selection_panel> competition_draw_selection_panel{};
}  // namespace vs2::game::call

// session_scene.cpp
namespace vs2::game::competition {
void clear_record_byte_4(uint32_t record);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07FB0C, game::competition::clear_record_byte_4> team_select_clear_flag_4{};
}  // namespace vs2::game::call

// session_settings_pack.cpp
namespace vs2::game::competition {
void session_unpack(uint32_t packed, ContextPointer context);
void session_pack(uint32_t packed, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0837D0, game::competition::session_unpack> session_unpack{};
inline constexpr GameFunction<0x0C083B40, game::competition::session_pack> session_pack{};
}  // namespace vs2::game::call

// slot_pairs.cpp
namespace vs2::game::competition {
void assign_match_sides(TeamCell& firstCell, TeamCell& secondCell, ContextPointer context);
void start_slot_pairs(uint32_t entry, ContextPointer context);
void read_slot_pairs(uint32_t record, TeamCell& first, TeamCell& second);
void read_slot_pairs_alt(uint32_t record, TeamCell& first, TeamCell& second);
void play_unattended_rounds(uint32_t record, ContextPointer context);
void start_round_match(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085898, game::competition::assign_match_sides> competition_assign_match_sides{};
inline constexpr GameFunction<0x0C086032, game::competition::start_slot_pairs> competition_start_slot_pairs{};
inline constexpr GameFunction<0x0C086AE4, game::competition::read_slot_pairs> competition_read_slot_pairs{};
inline constexpr GameFunction<0x0C086B56, game::competition::read_slot_pairs_alt> competition_read_slot_pairs_alt{};
inline constexpr GameFunction<0x0C086D2A, game::competition::play_unattended_rounds> competition_play_unattended_rounds{};
inline constexpr GameFunction<0x0C087E2C, game::competition::start_round_match> competition_start_round_match{};
}  // namespace vs2::game::call

// slot_record_scan.cpp
namespace vs2::game::competition {
int32_t scan_open_cells(uint32_t record, uint32_t cell, uint32_t round);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C087FEE, game::competition::scan_open_cells> competition_slot_record_scan{};
}  // namespace vs2::game::call

// team_select_grid.cpp
namespace vs2::game::competition {
void team_select_grid_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08104E, game::competition::team_select_grid_step> team_select_grid_step{};
}  // namespace vs2::game::call

// team_select_screen.cpp
namespace vs2::game::competition {
int32_t team_select_setup_step(uint32_t record, ContextPointer context);
void team_select_choose_step(uint32_t record, ContextPointer context);
int32_t team_select_screen_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::competition
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07FB38, game::competition::team_select_setup_step> team_select_setup_step{};
inline constexpr GameFunction<0x0C08035C, game::competition::team_select_choose_step> team_select_choose_step{};
inline constexpr GameFunction<0x0C08099C, game::competition::team_select_screen_step> team_select_screen_step{};
}  // namespace vs2::game::call
