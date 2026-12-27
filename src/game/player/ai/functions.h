// Functions of src/game/player/ai that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "math/vector.h"
#include "player/action_word.h"
#include "camera/camera_record.h"

// action_allowed.cpp
namespace vs2::game::player {
int32_t action_vetoed(uint32_t player, uint32_t other, ActionChoice& choice, uint32_t modeWord, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0629B4, game::player::action_vetoed> ai_action_vetoed{};
}  // namespace vs2::game::call

// action_apply.cpp
namespace vs2::game::player {
int32_t pipeline_apply_action(uint32_t slot, uint32_t player, uint32_t record, ActionWord& action, uint32_t argument0,
                              uint32_t argument1, uint8_t mode, int32_t wanted, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C061078, game::player::pipeline_apply_action> ai_pipeline_apply_action{};
}  // namespace vs2::game::call

// action_blocks.cpp
namespace vs2::game::player {
// Addresses of the option table and the row table of an action.
struct OptionBlocks {
    uint32_t options, rows;
};
int32_t select_action_blocks(uint32_t out, uint32_t player, uint32_t value, OptionBlocks& blocks, uint8_t mode, uint8_t kind,
                             uint8_t code, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05B8DA, game::player::select_action_blocks> ai_select_action_blocks{};
}  // namespace vs2::game::call

// action_candidates.cpp
namespace vs2::game::player {
void ai_build_action_candidates(uint32_t out, uint32_t player, ActionChoice& choice, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AE0EA, game::player::ai_build_action_candidates> ai_build_action_candidates{};
}  // namespace vs2::game::call

// action_chain.cpp
namespace vs2::game::player {
int32_t check_action_chain(uint32_t player, uint32_t partner, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06FAF4, game::player::check_action_chain> ai_check_action_chain{};
}  // namespace vs2::game::call

// action_checks.cpp
namespace vs2::game::player {
int32_t action_pick_heading(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07D9D0, game::player::action_pick_heading> ai_action_pick_heading{};
}  // namespace vs2::game::call

// action_code_gate.cpp
namespace vs2::game::player {
int32_t action_code_position_gate(uint32_t ai, uint32_t player, uint32_t fallbackTarget, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05C260, game::player::action_code_position_gate> ai_action_code_position_gate{};
}  // namespace vs2::game::call

// action_code_store.cpp
namespace vs2::game::player {
int32_t pick_action_code_store_index(uint32_t /*unused*/, uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C065028, game::player::pick_action_code_store_index> ai_pick_action_code_store_index{};
}  // namespace vs2::game::call

// action_decide.cpp
namespace vs2::game::player {
int32_t ai_action_list_gate(uint32_t out, uint32_t player, ActionChoice& choice, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ADF18, game::player::ai_action_list_gate> ai_action_list_gate{};
}  // namespace vs2::game::call

// action_dispatch.cpp
namespace vs2::game::player {
void dispatch_action(uint32_t state, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09CF2C, game::player::dispatch_action> player_dispatch_action{};
}  // namespace vs2::game::call

// action_entry.cpp
namespace vs2::game::player {
void ai_start_action_entry(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05E624, game::player::ai_start_action_entry> ai_start_action_entry{};
}  // namespace vs2::game::call

// action_factor.cpp
namespace vs2::game::player {
float ai_action_factor(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06E6E4, game::player::ai_action_factor> ai_action_factor{};
}  // namespace vs2::game::call

// action_flags.cpp
namespace vs2::game::player {
void ai_action_flags(uint32_t record, uint32_t player, uint32_t& flags, ContextPointer context);
int32_t action_field_conflict(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06AB60, game::player::ai_action_flags> ai_collect_action_flags{};
inline constexpr GameFunction<0x0C06AD10, game::player::action_field_conflict> ai_action_field_conflict{};
}  // namespace vs2::game::call

// action_pipeline.cpp
namespace vs2::game::player {
void pipeline_resolve_action_word(uint32_t slot, uint32_t player, ActionWord& action, uint32_t record, ActionChoice& choice,
                                  ContextPointer context);
int32_t pipeline_choose_side(uint32_t slot, uint32_t player, uint32_t object, uint32_t record, uint32_t mirroredSide,
                             ActionWord& candidate, ContextPointer context);
void pipeline_prepare_action(uint32_t slot, uint32_t player, ActionChoice& out, uint32_t mode, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0616AE, game::player::pipeline_resolve_action_word> ai_pipeline_resolve_action_word{};
inline constexpr GameFunction<0x0C061AC6, game::player::pipeline_choose_side> ai_pipeline_choose_side{};
inline constexpr GameFunction<0x0C062004, game::player::pipeline_prepare_action> ai_pipeline_prepare_action{};
}  // namespace vs2::game::call

// action_select.cpp
namespace vs2::game::player {
void select_ai_action(uint32_t step, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07C804, game::player::select_ai_action> ai_select_action{};
}  // namespace vs2::game::call

// action_variant.cpp
namespace vs2::game::player {
uint32_t action_variant(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05CEFA, game::player::action_variant> ai_action_variant{};
}  // namespace vs2::game::call

// action_weight_adjust.cpp
namespace vs2::game::player {
int32_t action_weight_adjust(uint32_t player, float distance, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E5058, game::player::action_weight_adjust> ai_action_weight_adjust{};
}  // namespace vs2::game::call

// actions.cpp
namespace vs2::game::player {
int32_t roll_reaction(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06FBD4, game::player::roll_reaction> ai_roll_reaction{};
}  // namespace vs2::game::call

// active_check.cpp
namespace vs2::game::player {
int32_t active_state_test(uint32_t slot, uint32_t player, ContextPointer context);
int32_t eligibility_test(uint32_t slot, uint32_t player, uint32_t flag_in, ContextPointer context);
uint32_t take_matching_entry(uint32_t slot, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05E1E2, game::player::active_state_test> ai_active_state_test{};
inline constexpr GameFunction<0x0C05EBC8, game::player::eligibility_test> ai_eligibility_test{};
inline constexpr GameFunction<0x0C070798, game::player::take_matching_entry> ai_take_matching_entry{};
}  // namespace vs2::game::call

// aim.cpp
namespace vs2::game::player {
void pick_selector_table(uint32_t player, uint32_t mode, uint8_t& outSelector, uint32_t& outTable,
                         ContextPointer context);
int32_t candidate_qualifies(uint32_t player, uint32_t other, ActionChoice& choice, ContextPointer context);
int32_t clamp_aim_offset(uint32_t player, ContextPointer context);
void snap_heading(uint32_t player);
int32_t roll_action(uint32_t progress, uint32_t player, uint8_t& out, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05D23A, game::player::pick_selector_table> ai_pick_selector_table{};
inline constexpr GameFunction<0x0C062790, game::player::candidate_qualifies> ai_candidate_qualifies{};
inline constexpr GameFunction<0x0C0674FC, game::player::clamp_aim_offset> ai_clamp_aim_offset{};
inline constexpr GameFunction<0x0C07BE24, game::player::snap_heading> ai_snap_heading_step{};
inline constexpr GameFunction<0x0C07BF82, game::player::roll_action> ai_roll_action{};
}  // namespace vs2::game::call

// aim_candidates.cpp
namespace vs2::game::player {
int32_t pick_first_candidate(uint32_t record, ContextPointer context);
int32_t action_find_target(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F1194, game::player::pick_first_candidate> player_pick_first_candidate{};
inline constexpr GameFunction<0x0C0F1260, game::player::action_find_target> player_action_find_target{};
}  // namespace vs2::game::call

// aim_heading.cpp
namespace vs2::game::player {
void update_aim_heading(uint32_t player, uint32_t target, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0678B4, game::player::update_aim_heading> ai_update_aim_heading{};
}  // namespace vs2::game::call

// aim_point.cpp
namespace vs2::game::player {
int32_t team_update_aim_point(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F1054, game::player::team_update_aim_point> team_update_aim_point{};
}  // namespace vs2::game::call

// anchor_point.cpp
namespace vs2::game::player {
float kind_height_difference(uint32_t holder, uint32_t player);
void place_at_player_anchor(uint32_t player, uint32_t which, ContextPointer context);
void place_at_turned_anchor(uint32_t /*unused*/, uint32_t objectIndex, uint32_t flags, uint32_t heading, float dx,
                            float dz, uint8_t selector, ContextPointer context);
void place_at_kind_anchor(uint32_t player, uint32_t objectIndex, uint32_t flags, uint32_t heading, float dx, float dz,
                          ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C068AFC, game::player::kind_height_difference> ai_kind_height_difference{};
inline constexpr GameFunction<0x0C068B74, game::player::place_at_player_anchor> ai_place_at_player_anchor{};
inline constexpr GameFunction<0x0C068CB8, game::player::place_at_turned_anchor> ai_place_at_turned_anchor{};
inline constexpr GameFunction<0x0C068D30, game::player::place_at_kind_anchor> ai_place_at_kind_anchor{};
}  // namespace vs2::game::call

// attempt_dispatcher.cpp
namespace vs2::game::player {
void player_attempt_dispatcher(uint32_t slot, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05DC4C, game::player::player_attempt_dispatcher> ai_player_attempt_dispatcher{};
}  // namespace vs2::game::call

// ball_intercept.cpp
namespace vs2::game::player {
void intercept_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A10E2, game::player::intercept_step> ai_intercept_step{};
}  // namespace vs2::game::call

// bounds.cpp
namespace vs2::game::player {
// A turn bound: an angle bound, the turn's step and the divisor of its growth.
struct TurnBound {
    int32_t angle = 0, step = 0;
    float divisor = 0.0f;
};
// The bounds toward the wanted heading and away from it.
struct TurnBounds {
    TurnBound same, opposite;
};
void bounds_by_type(uint32_t player, uint32_t /*unused*/, TurnBounds& bounds);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067E10, game::player::bounds_by_type> ai_bounds_by_type{};
}  // namespace vs2::game::call

// candidate_gate.cpp
namespace vs2::game::player {
int32_t candidate_gate_by_kind(uint32_t slot, uint32_t player, ActionChoice& prepared, uint32_t entry, uint32_t row,
                               ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05BCD8, game::player::candidate_gate_by_kind> ai_candidate_gate_by_kind{};
}  // namespace vs2::game::call

// candidate_rating.cpp
namespace vs2::game::player {
int32_t candidate_rating(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06465C, game::player::candidate_rating> ai_candidate_rating{};
}  // namespace vs2::game::call

// cell_decider.cpp
namespace vs2::game::player {
int32_t action_decider_first(uint32_t slot, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C063790, game::player::action_decider_first> ai_action_decider_first{};
}  // namespace vs2::game::call

// chase.cpp
namespace vs2::game::player {
int32_t step_follow_ball(uint32_t step, uint32_t value, ContextPointer context);
int32_t step_follow_lane(uint32_t step, ContextPointer context);
int32_t chase_step(uint32_t step);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A252C, game::player::step_follow_ball> ai_step_follow_ball{};
inline constexpr GameFunction<0x0C0A3588, game::player::step_follow_lane> ai_step_follow_lane{};
inline constexpr GameFunction<0x0C0A3FBC, game::player::chase_step> ai_chase_step{};
}  // namespace vs2::game::call

// chase_point.cpp
namespace vs2::game::player {
int32_t ai_chase_world_point(uint32_t actor, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A45D4, game::player::ai_chase_world_point> ai_chase_world_point{};
}  // namespace vs2::game::call

// checks.cpp
namespace vs2::game::player {
int32_t action_allowed(uint32_t player, uint32_t owner, uint32_t candidate, uint32_t mode);
void zone_cell_pair(uint32_t player, uint32_t other, ActionChoice& out, ContextPointer context);
void pick_pass_code(uint32_t table_owner, uint32_t player, ActionChoice& result, ContextPointer context);
int32_t situation_code(uint32_t player, uint32_t other, ContextPointer context);
int32_t collision_radii(uint32_t player, float& outFirst, float& outSecond);
int32_t zone_limit_reached(uint32_t player, float& out, ContextPointer context);
void start_formation_step(uint32_t player, uint32_t other);
void init_from_entry(uint32_t player, uint32_t source, ContextPointer context);
int32_t cached_pair_midpoint(uint32_t record, uint32_t key, uint32_t pair, float& outX, float& outZ);
void collect_pair_midpoints(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C061600, game::player::action_allowed> ai_action_allowed{};
inline constexpr GameFunction<0x0C06249E, game::player::pick_pass_code> ai_pick_pass_code{};
inline constexpr GameFunction<0x0C0625C2, game::player::zone_cell_pair> ai_zone_cell_pair{};
inline constexpr GameFunction<0x0C06459A, game::player::situation_code> ai_situation_code{};
inline constexpr GameFunction<0x0C06553A, game::player::collision_radii> player_get_collision_radii{};
inline constexpr GameFunction<0x0C06811C, game::player::zone_limit_reached> ai_zone_limit_reached{};
inline constexpr GameFunction<0x0C06A8F2, game::player::start_formation_step> ai_start_formation_step{};
inline constexpr GameFunction<0x0C06B43E, game::player::init_from_entry> player_init_from_entity{};
inline constexpr GameFunction<0x0C07AA60, game::player::cached_pair_midpoint> ai_cached_pair_midpoint{};
inline constexpr GameFunction<0x0C07AAB2, game::player::collect_pair_midpoints> ai_collect_pair_midpoints{};
}  // namespace vs2::game::call

// choice_slots.cpp
namespace vs2::game::player {
void copy_byte_13_and_clear(uint32_t record, ContextPointer context);
void store_rounded_angle(uint32_t source, uint32_t player);
void init_choice_entry_table(uint32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07BE18, game::player::copy_byte_13_and_clear> ai_copy_byte_13_and_clear{};
inline constexpr GameFunction<0x0C07EF28, game::player::store_rounded_angle> ai_store_rounded_angle{};
inline constexpr GameFunction<0x0C07F5DA, game::player::init_choice_entry_table> ai_init_choice_entry_table{};
}  // namespace vs2::game::call

// choice_table.cpp
namespace vs2::game::player {
void pick_choice_table(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07F15A, game::player::pick_choice_table> ai_pick_choice_table{};
}  // namespace vs2::game::call

// class1_move.cpp
namespace vs2::game::player {
int32_t finish_class1_move(uint32_t move, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06DA14, game::player::finish_class1_move> ai_finish_class1_move{};
}  // namespace vs2::game::call

// clear_action.cpp
namespace vs2::game::player {
int32_t target_ahead_of_ball(uint32_t /*step*/, uint32_t /*player*/, uint32_t target, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07F7EA, game::player::target_ahead_of_ball> ai_target_ahead_of_ball{};
}  // namespace vs2::game::call

// clear_target_heading.cpp
namespace vs2::game::player {
uint32_t find_clear_target_heading(uint32_t record, uint32_t& out, ContextPointer context, float x, float z);
uint32_t find_clear_target_narrow(uint32_t record, uint32_t& out, ContextPointer context, float x, float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3878, game::player::find_clear_target_heading> ai_find_clear_target_heading{};
inline constexpr GameFunction<0x0C0A393E, game::player::find_clear_target_narrow> ai_find_clear_target_narrow{};
}  // namespace vs2::game::call

// code_filter.cpp
namespace vs2::game::player {
int32_t code_allowed(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05C99E, game::player::code_allowed> ai_code_allowed{};
}  // namespace vs2::game::call

// continue_check.cpp
namespace vs2::game::player {
int32_t ai_continue_check(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09EA04, game::player::ai_continue_check> ai_continue_check{};
}  // namespace vs2::game::call

// corner_turn_limit.cpp
namespace vs2::game::player {
int32_t turn_limit_near_corner(camera::CameraRecord& cam,int32_t limit,float x,float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079298, game::player::turn_limit_near_corner> player_turn_limit_near_corner{};
}  // namespace vs2::game::call

// cover_offset.cpp
namespace vs2::game::player {
int32_t ai_cover_offset_step(uint32_t actor, uint32_t source, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A21CC, game::player::ai_cover_offset_step> ai_cover_offset_step{};
}  // namespace vs2::game::call

// cover_point.cpp
namespace vs2::game::player {
int32_t ai_cover_point(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A158A, game::player::ai_cover_point> ai_cover_point_step{};
}  // namespace vs2::game::call

// cross_action.cpp
namespace vs2::game::player {
int32_t evaluate_cross(uint32_t step, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07D0E8, game::player::evaluate_cross> ai_evaluate_cross_action{};
}  // namespace vs2::game::call

// defend_enter.cpp
namespace vs2::game::player {
void ai_defend_step(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09E0C8, game::player::ai_defend_step> ai_defend_step{};
}  // namespace vs2::game::call

// dispatch.cpp
namespace vs2::game::player {
void refresh_from_entry(uint32_t player, uint32_t other);
void advance_state_counters(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06A990, game::player::refresh_from_entry> ai_refresh_from_entry{};
inline constexpr GameFunction<0x0C07702C, game::player::advance_state_counters> ai_advance_state_counters{};
}  // namespace vs2::game::call

// drop_point_choice.cpp
namespace vs2::game::player {
int32_t choose_drop_point(uint32_t player, uint32_t row, uint32_t nowArg, uint32_t& outSequence, float x, float z,
                          float& outX, float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E2330, game::player::choose_drop_point> ai_choose_drop_point{};
}  // namespace vs2::game::call

// entity_checks.cpp
namespace vs2::game::player {
int32_t zone_action_check(uint32_t player, uint32_t speedSource, ContextPointer context);
int32_t linked_facing_check(uint32_t player, ContextPointer context);
int32_t speed_limit_shortfall(uint32_t player, float& outShortfall, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05C6E2, game::player::zone_action_check> ai_zone_action_check{};
inline constexpr GameFunction<0x0C064864, game::player::linked_facing_check> ai_linked_facing_check{};
inline constexpr GameFunction<0x0C06821A, game::player::speed_limit_shortfall> ai_speed_limit_shortfall{};
}  // namespace vs2::game::call

// entry_flag_word.cpp
namespace vs2::game::player {
uint32_t build_entry_flag_word(uint32_t ai, uint32_t entry, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06A9F8, game::player::build_entry_flag_word> ai_build_entry_flag_word{};
}  // namespace vs2::game::call

// entry_timing.cpp
namespace vs2::game::player {
float time_left(uint32_t object, uint32_t key, float now);
int32_t steps_until_entry(uint32_t object, uint32_t key);
void store_context_pair(PointXZ& out, uint32_t a, uint32_t b, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0682A0, game::player::time_left> ai_time_left_for_entry{};
inline constexpr GameFunction<0x0C0686AE, game::player::steps_until_entry> ai_steps_until_entry{};
inline constexpr GameFunction<0x0C068958, game::player::store_context_pair> ai_copy_context_point{};
}  // namespace vs2::game::call

// event_blocks.cpp
namespace vs2::game::player {
void event_block_default(uint32_t ai);
void event_block_mode1(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C069320, game::player::event_block_default> ai_event_block_default{};
inline constexpr GameFunction<0x0C069334, game::player::event_block_mode1> ai_event_block_mode1{};
}  // namespace vs2::game::call

// event_team_state.cpp
namespace vs2::game::player {
void team_state_block_init(uint32_t block, uint32_t entry, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0695D4, game::player::team_state_block_init> ai_team_state_block_init{};
}  // namespace vs2::game::call

// face_selected.cpp
namespace vs2::game::player {
void ai_face_selected(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06D42A, game::player::ai_face_selected> ai_face_selected{};
}  // namespace vs2::game::call

// facing_check.cpp
namespace vs2::game::player {
int32_t check_facing(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06F95A, game::player::check_facing> ai_check_facing{};
}  // namespace vs2::game::call

// fast_ball_stage.cpp
namespace vs2::game::player {
int32_t try_fast_ball_stage7(uint32_t /*slot: unused*/, uint32_t player, uint32_t flag, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05B7C2, game::player::try_fast_ball_stage7> ai_try_fast_ball_stage7{};
}  // namespace vs2::game::call

// follow_cost.cpp
namespace vs2::game::player {
int32_t follow_candidate(uint32_t step, int32_t entries, uint32_t kind, uint32_t mode, ContextPointer context);
int32_t follow_point_within_budget(uint32_t step, uint32_t flag, int32_t budget, float x, float z);
void follow_entry_cost(uint32_t step, int32_t entries, uint32_t kind, uint32_t mode, uint32_t& count,
                       float& allowance);
void follow_base_cost(uint32_t step, uint32_t flag, uint32_t kind, uint32_t& count, float& allowance);
void follow_refresh_target(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A2618, game::player::follow_candidate> ai_follow_candidate{};
inline constexpr GameFunction<0x0C0A2888, game::player::follow_point_within_budget> ai_follow_point_within_budget{};
inline constexpr GameFunction<0x0C0A2972, game::player::follow_entry_cost> ai_follow_entry_cost{};
inline constexpr GameFunction<0x0C0A2A20, game::player::follow_base_cost> ai_follow_base_cost{};
inline constexpr GameFunction<0x0C0A2E9A, game::player::follow_refresh_target> ai_follow_refresh_target{};
}  // namespace vs2::game::call

// follow_event_offset.cpp
namespace vs2::game::player {
int32_t follow_event_offset_try(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3648, game::player::follow_event_offset_try> ai_follow_event_offset_try{};
}  // namespace vs2::game::call

// follow_event_point.cpp
namespace vs2::game::player {
int32_t follow_event_point_step(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3230, game::player::follow_event_point_step> ai_follow_event_point_step{};
}  // namespace vs2::game::call

// follow_queue_b.cpp
namespace vs2::game::player {
uint32_t follow_queue_b_try(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A240C, game::player::follow_queue_b_try> ai_follow_queue_b_try{};
}  // namespace vs2::game::call

// follow_state.cpp
namespace vs2::game::player {
int32_t update_follow(uint32_t follow, ContextPointer context);
int32_t finish_follow(uint32_t follow, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A0EE4, game::player::update_follow> ai_update_follow{};
inline constexpr GameFunction<0x0C0A1D0E, game::player::finish_follow> ai_finish_follow{};
}  // namespace vs2::game::call

// follow_track_index.cpp
namespace vs2::game::player {
int32_t follow_track_index_for_allowance(uint32_t step, float allowance, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A2AD8, game::player::follow_track_index_for_allowance> ai_follow_track_index_for_allowance{};
}  // namespace vs2::game::call

// follow_track_sample.cpp
namespace vs2::game::player {
int32_t follow_track_sample_try(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A267A, game::player::follow_track_sample_try> ai_follow_track_sample_try{};
}  // namespace vs2::game::call

// formation_rows.cpp
namespace vs2::game::player {
void set_three_rows(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C089AA0, game::player::set_three_rows> ai_set_three_rows{};
}  // namespace vs2::game::call

// formation_step.cpp
namespace vs2::game::player {
void formation_step(uint32_t slot, uint32_t player, uint32_t animationArgument, uint32_t mirror, float stepLength,
                    ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C069B70, game::player::formation_step> ai_formation_step{};
}  // namespace vs2::game::call

// frame.cpp
namespace vs2::game::player {
int32_t player_turn_delta_abs(uint32_t player, ContextPointer context);
void player_ai_pick_target_point(uint32_t player, ContextPointer context);
void player_event_cleanup(uint32_t ai);
void player_ai_update_role_pose(uint32_t ai, int32_t mode);
void player_ai_resync_state(uint32_t ai);
void player_ai_check_pair_metrics(uint32_t ai, ContextPointer context);
void player_reset_when_idle(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E38D8, game::player::player_turn_delta_abs> player_turn_delta_abs{};
inline constexpr GameFunction<0x0C0E447E, game::player::player_ai_pick_target_point> player_ai_pick_target_point{};
inline constexpr GameFunction<0x0C0E5ED8, game::player::player_event_cleanup> player_event_cleanup{};
inline constexpr GameFunction<0x0C0E68E0, game::player::player_ai_update_role_pose> player_ai_update_role_pose{};
inline constexpr GameFunction<0x0C0E6AA0, game::player::player_ai_resync_state> player_ai_resync_state{};
inline constexpr GameFunction<0x0C0E8440, game::player::player_ai_check_pair_metrics> player_ai_check_pair_metrics{};
inline constexpr GameFunction<0x0C0F8660, game::player::player_reset_when_idle> player_reset_when_idle{};
}  // namespace vs2::game::call

// goal_aim.cpp
namespace vs2::game::player {
int32_t heading_on_goal(uint32_t ai, uint32_t player, ContextPointer context);
int32_t heading_between_posts(uint32_t /*unused*/, uint32_t player, uint32_t heading, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062F7A, game::player::heading_on_goal> ai_heading_on_goal{};
inline constexpr GameFunction<0x0C0630A0, game::player::heading_between_posts> ai_heading_between_posts{};
}  // namespace vs2::game::call

// goal_guard.cpp
namespace vs2::game::player {
void ai_choose_actor_slot(uint32_t actor, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09D218, game::player::ai_choose_actor_slot> ai_choose_actor_slot{};
}  // namespace vs2::game::call

// goal_heading_attempt.cpp
namespace vs2::game::player {
void attempt_goal_heading_action(uint32_t slot, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05F1F6, game::player::attempt_goal_heading_action> ai_attempt_goal_heading_action{};
}  // namespace vs2::game::call

// guard_arc.cpp
namespace vs2::game::player {
int32_t ai_guard_step(uint32_t actor, uint32_t kind, ContextPointer context);
void ai_guard_arc_point(uint32_t actor, float& outX, float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A0C7C, game::player::ai_guard_step> ai_guard_step{};
inline constexpr GameFunction<0x0C0A2ED6, game::player::ai_guard_arc_point> ai_guard_arc_point{};
}  // namespace vs2::game::call

// heading_checks.cpp
namespace vs2::game::player {
int32_t heading_window_check(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062E94, game::player::heading_window_check> ai_heading_window_check{};
}  // namespace vs2::game::call

// heading_step.cpp
namespace vs2::game::player {
void ai_heading_step(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06C860, game::player::ai_heading_step> ai_heading_step{};
}  // namespace vs2::game::call

// heading_target.cpp
namespace vs2::game::player {
void place_first_target(uint32_t targets, uint32_t player, ContextPointer context);
void place_heading_target(uint32_t targets, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AE4E2, game::player::place_first_target> ai_place_first_target{};
inline constexpr GameFunction<0x0C0AE7F8, game::player::place_heading_target> ai_place_heading_target{};
}  // namespace vs2::game::call

// heading_window.cpp
namespace vs2::game::player {
int32_t heading_in_target_window(uint32_t player, float x, float z, ContextPointer context);
int32_t heading_within_window(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09DF94, game::player::heading_in_target_window> ai_heading_in_target_window{};
inline constexpr GameFunction<0x0C0AE794, game::player::heading_within_window> ai_heading_within_window{};
}  // namespace vs2::game::call

// intent.cpp
namespace vs2::game::player {
uint32_t start_pair_state(uint32_t player, uint32_t other, ContextPointer context);
void select_active_entry(uint32_t player, uint32_t other);
int32_t active_intent(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070204, game::player::start_pair_state> ai_start_pair_state{};
inline constexpr GameFunction<0x0C07057C, game::player::select_active_entry> ai_select_active_entry{};
inline constexpr GameFunction<0x0C07061E, game::player::active_intent> ai_has_active_intent{};
}  // namespace vs2::game::call

// intercept.cpp
namespace vs2::game::player {
// How a player reaches a point of the ball's track, as the AI record keeps it.
struct InterceptCandidate {
    uint32_t steps = 0;                  // frames until the point is reached
    uint8_t usable = 0;
    uint8_t unused[3] = {};
    PointXZ velocity;                    // the speed needed along the heading
    float speed = 0.0f;
    uint32_t heading = 0;                // binary angle
    float height = 0.0f;
    float x = 0.0f, y = 0.0f, z = 0.0f;  // the point
    PointXZ offset;                      // where the player stands to reach it
    uint32_t lead = 0;
};
int32_t ai_intercept_test(uint32_t player, float time, uint32_t pair, InterceptCandidate& candidate, float rate,
                          ContextPointer context);
int32_t ai_point_target_test(uint32_t player, InterceptCandidate& candidate, float time, float rate, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C065874, game::player::ai_intercept_test> ai_intercept_test{};
inline constexpr GameFunction<0x0C065A38, game::player::ai_point_target_test> ai_point_target_test{};
}  // namespace vs2::game::call

// intercept_judge.cpp
namespace vs2::game::player {
int32_t intercept_point_judge(uint32_t player, uint32_t pair, PointXZ& point, InterceptCandidate& candidate, float time,
                              float rate, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C065C02, game::player::intercept_point_judge> ai_intercept_point_judge{};
}  // namespace vs2::game::call

// intercept_state.cpp
namespace vs2::game::player {
void ai_refresh_intercept(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06CEEC, game::player::ai_refresh_intercept> ai_refresh_intercept{};
}  // namespace vs2::game::call

// kind4_action.cpp
namespace vs2::game::player {
int32_t attempt_kind4_action(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C063F04, game::player::attempt_kind4_action> ai_attempt_kind4_action{};
}  // namespace vs2::game::call

// kind4_option_index.cpp
namespace vs2::game::player {
int32_t kind4_best_option_index(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06492C, game::player::kind4_best_option_index> ai_kind4_best_option_index{};
}  // namespace vs2::game::call

// kind4_target.cpp
namespace vs2::game::player {
int32_t kind4_target_search(uint32_t record, uint32_t player, uint32_t pass, int32_t& outTurn, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0641AE, game::player::kind4_target_search> ai_kind4_target_search{};
}  // namespace vs2::game::call

// lane_action_record.cpp
namespace vs2::game::player {
int32_t fill_lane_action_record(uint32_t ai, uint32_t player, uint32_t mode, uint32_t anySlot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07DD00, game::player::fill_lane_action_record> ai_fill_lane_action_record{};
}  // namespace vs2::game::call

// lane_mate.cpp
namespace vs2::game::player {
int32_t find_lane_mate(uint32_t ai, uint32_t player, uint32_t /*unused*/, uint32_t lanes, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E326, game::player::find_lane_mate> ai_find_lane_mate{};
}  // namespace vs2::game::call

// lane_search.cpp
namespace vs2::game::player {
int32_t nearest_in_lane(ContextPointer context, int32_t side, int32_t firstOffset, float x0, float z0, float x1,
                        float z1, float minDistance, float maxOffset);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E1936, game::player::nearest_in_lane> player_nearest_in_lane{};
}  // namespace vs2::game::call

// leaf_checks.cpp
namespace vs2::game::player {
int32_t entry_type_eligible(uint32_t /*unused*/, uint32_t entry);
int32_t record_in_play(uint32_t record, ContextPointer context);
void clear_pending(uint32_t record, ContextPointer context);
void clear_pending_unless(uint32_t record, uint32_t value, ContextPointer context);
void set_pending(uint32_t record, uint32_t value, int32_t count, ContextPointer context);
int32_t record_due(uint32_t record, ContextPointer context);
float ball_offset_abs(uint32_t player, ContextPointer context);
int32_t entry_code_blocked(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06899A, game::player::entry_type_eligible> ai_entry_type_eligible{};
inline constexpr GameFunction<0x0C096C4C, game::player::record_in_play> ai_record_in_play{};
inline constexpr GameFunction<0x0C096E72, game::player::clear_pending> ai_clear_pending{};
inline constexpr GameFunction<0x0C096EA0, game::player::clear_pending_unless> ai_clear_pending_unless{};
inline constexpr GameFunction<0x0C096EEA, game::player::set_pending> ai_set_pending{};
inline constexpr GameFunction<0x0C09D58E, game::player::record_due> ai_record_due{};
inline constexpr GameFunction<0x0C0B1068, game::player::ball_offset_abs> ai_ball_offset_abs{};
inline constexpr GameFunction<0x0C0B1088, game::player::entry_code_blocked> ai_entry_code_blocked{};
}  // namespace vs2::game::call

// marked_player.cpp
namespace vs2::game::player {
void player_ai_mark_player_on_cycle(uint32_t player, uint32_t number, int32_t period, int32_t window,
                                    ContextPointer context);
void player_ai_mark_default_on_cycle(uint32_t player, int32_t period, int32_t window, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E3828, game::player::player_ai_mark_player_on_cycle> player_ai_mark_player_on_cycle{};
inline constexpr GameFunction<0x0C0E3894, game::player::player_ai_mark_default_on_cycle> player_ai_mark_default_on_cycle{};
}  // namespace vs2::game::call

// mode_flags.cpp
namespace vs2::game::player {
void set_mode_flag(uint32_t player, uint32_t flag, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0702D4, game::player::set_mode_flag> ai_release_mode_flag{};
}  // namespace vs2::game::call

// move_probe_target.cpp
namespace vs2::game::player {
int32_t start_move_probe_target(uint32_t player, uint32_t descriptor, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C066FB2, game::player::start_move_probe_target> ai_start_move_probe_target{};
}  // namespace vs2::game::call

// nearest_in_half.cpp
namespace vs2::game::player {
float nearest_outfield_in_half(ContextPointer context, int32_t side, int32_t& outIndex, float x, float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A27E8, game::player::nearest_outfield_in_half> team_nearest_outfield_in_half{};
}  // namespace vs2::game::call

// nearest_two_sides.cpp
namespace vs2::game::player {
void player_scan_nearest_two_sides(uint32_t record, float reach, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A43E6, game::player::player_scan_nearest_two_sides> player_scan_nearest_two_sides{};
}  // namespace vs2::game::call

// object_types.cpp
namespace vs2::game::player {
uint32_t chase_allowed(uint32_t player, uint32_t other, ActionChoice& choice, ContextPointer context);
int32_t classify_by_type(uint32_t record, uint32_t second);
void mark_contact(uint32_t player, uint32_t owner, uint32_t other, ContextPointer context);
int32_t slot_from_id(uint32_t id);
int32_t type_priority(uint32_t /*unused*/, uint32_t typeRecord, uint32_t side);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05BC54, game::player::chase_allowed> ai_chase_allowed{};
inline constexpr GameFunction<0x0C05D1B2, game::player::classify_by_type> ai_classify_by_type{};
inline constexpr GameFunction<0x0C062812, game::player::mark_contact> ai_mark_contact{};
inline constexpr GameFunction<0x0C0684F8, game::player::slot_from_id> player_slot_from_id{};
inline constexpr GameFunction<0x0C0688BC, game::player::type_priority> ai_type_priority{};
}  // namespace vs2::game::call

// offset_blend.cpp
namespace vs2::game::player {
void blend_offset(uint32_t anchor, uint32_t placed, uint32_t reverse, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C068DBA, game::player::blend_offset> ai_blend_offset{};
}  // namespace vs2::game::call

// option_code.cpp
namespace vs2::game::player {
int32_t option_code_by_distance_or_edge(uint32_t /*unused*/, uint32_t player, uint32_t kind, uint32_t mode,
                                        ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05BB08, game::player::option_code_by_distance_or_edge> ai_option_code_by_distance_or_edge{};
}  // namespace vs2::game::call

// option_gate.cpp
namespace vs2::game::player {
int32_t option_gate(ContextPointer context, uint32_t slot, uint32_t player, uint32_t option, uint32_t side,
                    uint8_t code, uint32_t time);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05CAF4, game::player::option_gate> ai_option_gate{};
}  // namespace vs2::game::call

// pair_body_contacts.cpp
namespace vs2::game::player {
void pair_step_a_separation_scan(uint32_t pair);
void pair_prepare_heading_distances(uint32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A904, game::player::pair_step_a_separation_scan> ai_pair_step_a_separation_scan{};
inline constexpr GameFunction<0x0C07B0AA, game::player::pair_prepare_heading_distances> ai_pair_prepare_heading_distances{};
}  // namespace vs2::game::call

// pair_claim.cpp
namespace vs2::game::player {
int32_t claim_decision(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C064E28, game::player::claim_decision> ai_claim_decision{};
}  // namespace vs2::game::call

// pair_contact.cpp
namespace vs2::game::player {
int32_t ai_plan_pair_contact(uint32_t player, uint32_t entry, uint32_t headingOffset, uint32_t option, float time,
                             uint32_t target, uint32_t candidate, ContextPointer context);
int32_t ai_contact_height_ok(uint32_t player, uint32_t object, uint32_t other, uint32_t pair, float height,
                             uint32_t candidate, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0662C6, game::player::ai_plan_pair_contact> ai_plan_pair_contact{};
inline constexpr GameFunction<0x0C06675C, game::player::ai_contact_height_ok> ai_contact_height_ok{};
}  // namespace vs2::game::call

// pair_contact_test.cpp
namespace vs2::game::player {
int32_t pair_contact_test(uint32_t player, uint32_t plan, uint32_t candidate, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C066968, game::player::pair_contact_test> ai_pair_contact_test{};
}  // namespace vs2::game::call

// pair_launch.cpp
namespace vs2::game::player {
void pair_launch_general(uint32_t record, uint32_t player, int32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06E8DC, game::player::pair_launch_general> ai_pair_launch_general{};
}  // namespace vs2::game::call

// pair_launch_posture.cpp
namespace vs2::game::player {
void pair_launch_posture_15_16(uint32_t record, uint32_t player, int32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06F3EA, game::player::pair_launch_posture_15_16> ai_pair_launch_posture_15_16{};
}  // namespace vs2::game::call

// pair_line_up.cpp
namespace vs2::game::player {
void pair_line_up(uint32_t firstNumber, uint32_t secondNumber, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B8206, game::player::pair_line_up> player_pair_line_up{};
}  // namespace vs2::game::call

// pair_midpoints.cpp
namespace vs2::game::player {
int32_t pair_midpoint3(uint32_t player, uint32_t pairIndex, float& outX, float& outY, float& outZ);
int32_t pair_midpoint(uint32_t player, uint32_t pairIndex, float& outX, float& outZ);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07BCC0, game::player::pair_midpoint3> ai_pair_midpoint3{};
inline constexpr GameFunction<0x0C07BD98, game::player::pair_midpoint> ai_pair_midpoint{};
}  // namespace vs2::game::call

// pair_probe_heading.cpp
namespace vs2::game::player {
int32_t pair_probed_headings_close(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06511A, game::player::pair_probed_headings_close> ai_pair_probed_headings_close{};
}  // namespace vs2::game::call

// pair_range.cpp
namespace vs2::game::player {
int32_t pair_range_result(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E10E, game::player::pair_range_result> ai_pair_range_result{};
}  // namespace vs2::game::call

// pair_rows_near_ball.cpp
namespace vs2::game::player {
int32_t pair_mark_rows_near_ball(uint32_t target, uint32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A92A, game::player::pair_mark_rows_near_ball> ai_pair_mark_rows_near_ball{};
}  // namespace vs2::game::call

// pair_scales.cpp
namespace vs2::game::player {
void pair_scales(uint32_t player, uint32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C066B8A, game::player::pair_scales> ai_pair_scales{};
}  // namespace vs2::game::call

// pair_scan.cpp
namespace vs2::game::player {
void ai_scan_pairs(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06E7D4, game::player::ai_scan_pairs> ai_scan_pairs{};
}  // namespace vs2::game::call

// pair_scan_near_ball.cpp
namespace vs2::game::player {
void pair_scan_mark_near_ball(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07AB38, game::player::pair_scan_mark_near_ball> ai_pair_scan_mark_near_ball{};
}  // namespace vs2::game::call

// pair_scan_rows.cpp
namespace vs2::game::player {
void pair_scan_team_rows(uint32_t pair, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07B71E, game::player::pair_scan_team_rows> ai_pair_scan_team_rows{};
}  // namespace vs2::game::call

// pair_select.cpp
namespace vs2::game::player {
void pair_step_entry(uint32_t pairs, ContextPointer context);
void pair_select_step(uint32_t pairs, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0961E6, game::player::pair_step_entry> ai_pair_step_entry{};
inline constexpr GameFunction<0x0C09628C, game::player::pair_select_step> ai_pair_select_step{};
}  // namespace vs2::game::call

// pair_state.cpp
namespace vs2::game::player {
void refresh_pair_state(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0698B0, game::player::refresh_pair_state> ai_refresh_pair_state{};
}  // namespace vs2::game::call

// pair_step_shift.cpp
namespace vs2::game::player {
void pair_step_shift_separate(uint32_t pairs);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07A918, game::player::pair_step_shift_separate> ai_pair_step_b_shift_separate{};
}  // namespace vs2::game::call

// partner_pair_check.cpp
namespace vs2::game::player {
int32_t partner_pair_check(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06C6EC, game::player::partner_pair_check> ai_partner_pair_check{};
}  // namespace vs2::game::call

// pass_block.cpp
namespace vs2::game::player {
int32_t pass_block_check(uint32_t player, uint32_t partner, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06FFE8, game::player::pass_block_check> ai_pass_block_check{};
}  // namespace vs2::game::call

// pass_marks.cpp
namespace vs2::game::player {
void mark_pass_candidates(uint32_t player, int32_t count, uint32_t checkHolder, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A48AE, game::player::mark_pass_candidates> ai_mark_pass_candidates{};
}  // namespace vs2::game::call

// pass_state.cpp
namespace vs2::game::player {
void update_pass_state(uint32_t ai, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E7248, game::player::update_pass_state> ai_update_pass_state{};
}  // namespace vs2::game::call

// phase_tick.cpp
namespace vs2::game::player {
void phase_tick(uint32_t state, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09CBD2, game::player::phase_tick> ai_phase_tick{};
}  // namespace vs2::game::call

// place_on_animation.cpp
namespace vs2::game::player {
int32_t place_on_animation(uint32_t move, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070AA8, game::player::place_on_animation> match_place_player_from_entity{};
}  // namespace vs2::game::call

// player_tick.cpp
namespace vs2::game::player {
void ai_player_tick(uint32_t controller, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07C608, game::player::ai_player_tick> ai_player_tick{};
}  // namespace vs2::game::call

// players_frame.cpp
namespace vs2::game::player {
uint32_t players_frame_step(uint32_t players, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C095D2E, game::player::players_frame_step> ai_players_frame_step{};
}  // namespace vs2::game::call

// point_open.cpp
namespace vs2::game::player {
int32_t ai_target_point_open(uint32_t actor, uint32_t record, uint8_t skipDiamond, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A20BC, game::player::ai_target_point_open> ai_target_point_open{};
}  // namespace vs2::game::call

// preset_action.cpp
namespace vs2::game::player {
uint32_t apply_preset_after_action_479(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C060FC2, game::player::apply_preset_after_action_479> ai_apply_preset_after_action_479{};
}  // namespace vs2::game::call

// press_owner.cpp
namespace vs2::game::player {
uint32_t ai_press_owner_target(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3798, game::player::ai_press_owner_target> ai_press_owner_target{};
}  // namespace vs2::game::call

// profile_values.cpp
namespace vs2::game::player {
int32_t table_row_value(uint32_t record, uint32_t row, uint32_t column, uint32_t mode, ContextPointer context);
int32_t interpolate_to_limit(uint32_t record, ContextPointer context);
void find_table_row(uint32_t player, uint32_t index, uint32_t& kind_out, uint32_t& limit_out, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E2AA, game::player::table_row_value> ai_table_row_value{};
inline constexpr GameFunction<0x0C09EAE4, game::player::interpolate_to_limit> ai_interpolate_to_limit{};
inline constexpr GameFunction<0x0C0A49DA, game::player::find_table_row> ai_find_table_row{};
}  // namespace vs2::game::call

// race_check.cpp
namespace vs2::game::player {
int32_t ai_target_wins_race(uint32_t actor, uint32_t target, uint32_t findNearest, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A2C86, game::player::ai_target_wins_race> ai_target_wins_race{};
}  // namespace vs2::game::call

// range_message.cpp
namespace vs2::game::player {
int32_t message_in_range(uint32_t /*unused*/, uint32_t player, math::Vec3& point, uint32_t message,
                         ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067B0E, game::player::message_in_range> ai_message_in_range{};
}  // namespace vs2::game::call

// rank_level.cpp
namespace vs2::game::player {
int32_t adjusted_rank(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07C678, game::player::adjusted_rank> ai_adjusted_rank_level{};
}  // namespace vs2::game::call

// reach_distance.cpp
namespace vs2::game::player {
float scaled_reach_distance(uint32_t record, float value, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3120, game::player::scaled_reach_distance> ai_scaled_reach_distance{};
}  // namespace vs2::game::call

// record_init.cpp
namespace vs2::game::player {
void ai_record_init(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0690F6, game::player::ai_record_init> ai_record_init{};
}  // namespace vs2::game::call

// record_updates.cpp
namespace vs2::game::player {
int32_t table_row_overlaps_masks(uint32_t index_address, ContextPointer context);
void store_speed_level(uint32_t record);
void reset_sub_records(uint32_t record);
void begin_record_for_source(uint32_t record, uint32_t source);
int32_t slot_code_is_two(uint32_t index, float value, float scale_check, ContextPointer context);
float ball_distance_to_point(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09C7B8, game::player::table_row_overlaps_masks> ai_table_row_overlaps_masks{};
inline constexpr GameFunction<0x0C0A2008, game::player::store_speed_level> ai_store_speed_level{};
inline constexpr GameFunction<0x0C0AD7DE, game::player::reset_sub_records> ai_record_reset_entries{};
inline constexpr GameFunction<0x0C0B06EC, game::player::begin_record_for_source> ai_begin_record_for_source{};
inline constexpr GameFunction<0x0C0B10BE, game::player::slot_code_is_two> ai_slot_code_is_two{};
inline constexpr GameFunction<0x0C0B13A8, game::player::ball_distance_to_point> ball_dist_to_point{};
}  // namespace vs2::game::call

// relation_checks.cpp
namespace vs2::game::player {
int32_t pair_mask_check(uint32_t first, uint32_t second, uint32_t& outFlag, ContextPointer context);
int32_t side_relation_check(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0653D4, game::player::pair_mask_check> ai_pair_mask_check{};
inline constexpr GameFunction<0x0C067A48, game::player::side_relation_check> ai_side_relation_check{};
}  // namespace vs2::game::call

// reposition.cpp
namespace vs2::game::player {
int32_t should_reposition(uint32_t ai, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06D860, game::player::should_reposition> ai_should_reposition{};
}  // namespace vs2::game::call

// role_overlap.cpp
namespace vs2::game::player {
int32_t role_overlap(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0655C8, game::player::role_overlap> ai_role_overlap{};
}  // namespace vs2::game::call

// scan.cpp
namespace vs2::game::player {
int32_t scan_players_in_zone(uint32_t object, float positionLimit, float playerLimit, ContextPointer context);
int32_t angle_gate(uint32_t player, uint32_t other, uint32_t record, uint32_t flag, ContextPointer context);
int32_t start_gate(uint32_t player, uint32_t other, uint32_t candidate, ContextPointer context);
int32_t pair_fields_present(uint32_t player, uint32_t other, ContextPointer context);
int32_t group_has_ready_player(uint32_t /*unused*/, uint32_t other, ContextPointer context);
void mark_target(uint32_t player, uint32_t other, ContextPointer context);
int32_t limit_check_current(uint32_t& outIndex, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05C622, game::player::scan_players_in_zone> ai_scan_players_in_zone{};
inline constexpr GameFunction<0x0C05D10C, game::player::angle_gate> ai_angle_gate{};
inline constexpr GameFunction<0x0C0650A4, game::player::start_gate> ai_start_gate{};
inline constexpr GameFunction<0x0C0654B0, game::player::pair_fields_present> ai_pair_fields_present{};
inline constexpr GameFunction<0x0C067F06, game::player::group_has_ready_player> ai_group_has_ready_player{};
inline constexpr GameFunction<0x0C06F740, game::player::mark_target> ai_mark_target{};
inline constexpr GameFunction<0x0C06F850, game::player::limit_check_current> ai_get_current_target{};
}  // namespace vs2::game::call

// seek_step.cpp
namespace vs2::game::player {
void seek_position_step(uint32_t seek, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4752, game::player::seek_position_step> ai_seek_position_step{};
}  // namespace vs2::game::call

// select.cpp
namespace vs2::game::player {
void ai_step_zone_counter(uint32_t ai, int8_t& counter, ContextPointer context);
int32_t ai_point_is_free_lane(uint32_t player, uint32_t zoneMask, ContextPointer context);
uint32_t ai_turn_heading(uint32_t player, uint32_t mode, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C9A62, game::player::ai_step_zone_counter> ai_step_zone_counter{};
inline constexpr GameFunction<0x0C0E33BE, game::player::ai_point_is_free_lane> ai_point_is_free_lane{};
inline constexpr GameFunction<0x0C0E3622, game::player::ai_turn_heading> ai_turn_heading{};
}  // namespace vs2::game::call

// serve_candidate.cpp
namespace vs2::game::player {
int32_t polar_candidate_scan(uint32_t player, float& x, float& z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BC828, game::player::polar_candidate_scan> ai_polar_candidate_scan{};
}  // namespace vs2::game::call

// set_slot.cpp
namespace vs2::game::player {
void set_action_slot(uint32_t record, uint32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09CB96, game::player::set_action_slot> player_set_action_slot{};
}  // namespace vs2::game::call

// shot_ready.cpp
namespace vs2::game::player {
void shot_ready_update(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06CC44, game::player::shot_ready_update> ai_shot_ready_update{};
}  // namespace vs2::game::call

// side_angle.cpp
namespace vs2::game::player {
uint32_t side_angle(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07C004, game::player::side_angle> ai_side_angle{};
}  // namespace vs2::game::call

// side_point.cpp
namespace vs2::game::player {
void side_point(PointXZ& out, uint32_t /*unused*/, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C063534, game::player::side_point> ai_side_point{};
}  // namespace vs2::game::call

// situation.cpp
namespace vs2::game::player {
void update_situation_code(uint32_t address, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09D400, game::player::update_situation_code> ai_update_situation_code{};
}  // namespace vs2::game::call

// slot_billboard.cpp
namespace vs2::game::player {
void slot_draw_billboard_frame(uint32_t slot, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F282, game::player::slot_draw_billboard_frame> ai_slot_draw_billboard_frame{};
}  // namespace vs2::game::call

// slot_checks.cpp
namespace vs2::game::player {
void add_table_score(uint32_t player, uint32_t row, uint32_t column, int16_t& sum_address);
int32_t slot_is_active(uint32_t slot, ContextPointer context);
int32_t slot_rank_phase(uint32_t index, ContextPointer context);
int32_t match_owner_byte(ContextPointer context);
float player_pair_distance(uint32_t value_address, ContextPointer context);
int32_t find_player_index(uint32_t index, ContextPointer context);
int32_t away_from_lines(uint32_t holder, ContextPointer context);
int32_t is_active_chaser(uint32_t holder);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E4C8, game::player::add_table_score> ai_add_table_score{};
inline constexpr GameFunction<0x0C07E844, game::player::slot_is_active> ai_slot_is_active{};
inline constexpr GameFunction<0x0C07EF50, game::player::slot_rank_phase> ai_slot_rank_phase{};
inline constexpr GameFunction<0x0C094F76, game::player::match_owner_byte> ai_match_owner_byte{};
inline constexpr GameFunction<0x0C095248, game::player::player_pair_distance> ai_player_pair_distance{};
inline constexpr GameFunction<0x0C09DF30, game::player::find_player_index> ai_active_slot_index{};
inline constexpr GameFunction<0x0C0A1F58, game::player::away_from_lines> ai_ball_away_from_lines{};
inline constexpr GameFunction<0x0C0A3F50, game::player::is_active_chaser> ai_is_active_chaser{};
}  // namespace vs2::game::call

// slot_record_step.cpp
namespace vs2::game::player {
void slot_record_step(ContextPointer context, uint32_t slot);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08EAE0, game::player::slot_record_step> ai_slot_record_step{};
}  // namespace vs2::game::call

// slot_record_update.cpp
namespace vs2::game::player {
void update_all_slot_records();
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08EF70, game::player::update_all_slot_records> ai_update_all_slots{};
}  // namespace vs2::game::call

// slot_signals.cpp
namespace vs2::game::player {
int32_t near_track_point(uint32_t pair, ContextPointer context);
int32_t slot_action_code(uint32_t side, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A3A10, game::player::near_track_point> ai_near_track_point{};
inline constexpr GameFunction<0x0C0A4804, game::player::slot_action_code> ai_slot_action_code{};
}  // namespace vs2::game::call

// slot_tick.cpp
namespace vs2::game::player {
void tick_ai_slots(ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F01A, game::player::tick_ai_slots> ai_tick_slots{};
}  // namespace vs2::game::call

// state.cpp
namespace vs2::game::player {
void sync_state_flag_0xc5(uint32_t player, uint32_t match);
void pair_positions(uint32_t first, uint32_t second, float& outFirst, float& outSecond);
int32_t pair_metric(uint32_t player, uint32_t pairIndex, float& out);
void lookup_triple(uint32_t player, uint32_t other);
bool motion_flag(uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C068F28, game::player::sync_state_flag_0xc5> player_sync_state_flag{};
inline constexpr GameFunction<0x0C068FF4, game::player::pair_positions> player_pair_positions{};
inline constexpr GameFunction<0x0C07BD40, game::player::pair_metric> player_pair_metric{};
inline constexpr GameFunction<0x0C07E502, game::player::lookup_triple> ai_lookup_state_triple{};
inline constexpr GameFunction<0x0C07EB04, game::player::motion_flag> player_check_motion_flag{};
}  // namespace vs2::game::call

// state_checks.cpp
namespace vs2::game::player {
int32_t ai_heading_may_stand(uint32_t step, uint32_t player, ContextPointer context);
int32_t late_phase_fast_check(uint32_t step, uint32_t player, ContextPointer context);
int32_t nudged_step_heading(uint32_t step, uint32_t player, ContextPointer context);
struct TurnHeadings {
    uint32_t primary = 0, secondary = 0;
};
void choose_turn_headings(uint32_t step, uint32_t player, TurnHeadings& out);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E85E, game::player::ai_heading_may_stand> ai_heading_may_stand{};
inline constexpr GameFunction<0x0C07EDF8, game::player::late_phase_fast_check> ai_late_phase_fast_check{};
inline constexpr GameFunction<0x0C07EE72, game::player::nudged_step_heading> ai_nudged_step_heading{};
inline constexpr GameFunction<0x0C07F6A8, game::player::choose_turn_headings> ai_choose_turn_headings{};
}  // namespace vs2::game::call

// state_code_step.cpp
namespace vs2::game::player {
void state_code_step(uint32_t record, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06B4BC, game::player::state_code_step> ai_state_code_step{};
}  // namespace vs2::game::call

// state_codes.cpp
namespace vs2::game::player {
int32_t state_code_check(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06D2E4, game::player::state_code_check> ai_state_code_check{};
}  // namespace vs2::game::call

// state_dispatch.cpp
namespace vs2::game::player {
void dispatch_player_state(camera::CameraRecord& cam,ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C077154, game::player::dispatch_player_state> player_dispatch_state{};
}  // namespace vs2::game::call

// state_follow_steps.cpp
namespace vs2::game::player {
void state_probe_helper(uint32_t first, uint32_t second);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BC33C, game::player::state_probe_helper> ai_state_probe_helper{};
}  // namespace vs2::game::call

// status_roll.cpp
namespace vs2::game::player {
int32_t roll_status(uint32_t player, uint32_t other, int8_t& status_address, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07DB6C, game::player::roll_status> ai_roll_status{};
}  // namespace vs2::game::call

// steering.cpp
namespace vs2::game::player {
void steer_to_point(uint32_t request, int32_t mode, uint32_t heading, float x, float z);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A408E, game::player::steer_to_point> ai_steer_to_point{};
}  // namespace vs2::game::call

// step_cursor.cpp
namespace vs2::game::player {
int32_t step_action_select(uint32_t selector, ContextPointer context);
int32_t step_apply_entry(uint32_t step, uint32_t player);
void pick_script(uint32_t step, ContextPointer context);
void step_follow_cues(uint32_t step, uint32_t player, ContextPointer context);
int32_t script_entry_value(uint32_t step, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07EC8C, game::player::step_action_select> ai_step_select_refresh{};
inline constexpr GameFunction<0x0C07F052, game::player::step_apply_entry> ai_step_apply_entry{};
inline constexpr GameFunction<0x0C07F0FC, game::player::pick_script> ai_pick_step_script{};
inline constexpr GameFunction<0x0C07F274, game::player::step_follow_cues> ai_step_follow_cues{};
inline constexpr GameFunction<0x0C07F65C, game::player::script_entry_value> ai_script_entry_value{};
}  // namespace vs2::game::call

// step_frame.cpp
namespace vs2::game::player {
void step_frame(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C077230, game::player::step_frame> player_step_frame{};
}  // namespace vs2::game::call

// target.cpp
namespace vs2::game::player {
void adjust_aim_offset(uint32_t first, uint32_t player, ContextPointer context);
void resolve_target(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06746C, game::player::adjust_aim_offset> ai_adjust_aim_offset{};
inline constexpr GameFunction<0x0C06F7B6, game::player::resolve_target> ai_resolve_target{};
}  // namespace vs2::game::call

// target_choice.cpp
namespace vs2::game::player {
uint32_t choose_target_point(uint32_t player, float& outX, float& outZ, uint32_t& outWeight, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E1D94, game::player::choose_target_point> ai_choose_target_point{};
}  // namespace vs2::game::call

// target_stores.cpp
namespace vs2::game::player {
int32_t turn_request_smoothstep(camera::CameraRecord& cam,uint32_t request);
void slot_random_offset(uint32_t slot, ContextPointer context);
void defend_store_target(uint32_t step, float x, float z, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C079448, game::player::turn_request_smoothstep> ai_turn_request_smoothstep{};
inline constexpr GameFunction<0x0C08F19C, game::player::slot_random_offset> ai_slot_random_offset{};
inline constexpr GameFunction<0x0C0A150C, game::player::defend_store_target> ai_defend_store_target{};
}  // namespace vs2::game::call

// target_weight.cpp
namespace vs2::game::player {
int32_t target_weight(uint32_t subject, uint32_t target, uint32_t angle, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07DFE0, game::player::target_weight> ai_target_weight{};
}  // namespace vs2::game::call

// target_window.cpp
namespace vs2::game::player {
int32_t target_in_window(uint32_t record, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0686F4, game::player::target_in_window> ai_target_in_window{};
}  // namespace vs2::game::call

// team_radius.cpp
namespace vs2::game::player {
int32_t team_member_within_radius(ContextPointer context, uint32_t player, float radius);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07E58C, game::player::team_member_within_radius> ai_team15_member_within_radius{};
}  // namespace vs2::game::call

// tick.cpp
namespace vs2::game::player {
void ai_update_request(uint32_t request, uint32_t player, ContextPointer context);
void ai_serve_request(uint32_t request, uint32_t player, ContextPointer context);
void ai_request8_move_to_point(uint32_t player, ContextPointer context);
void player_ai_tick(uint32_t ai, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BC446, game::player::ai_update_request> ai_update_request{};
inline constexpr GameFunction<0x0C0BC5C6, game::player::ai_serve_request> ai_serve_request{};
inline constexpr GameFunction<0x0C0DAEE4, game::player::ai_request8_move_to_point> ai_request8_move_to_point{};
inline constexpr GameFunction<0x0C0E66DC, game::player::player_ai_tick> player_ai_tick{};
}  // namespace vs2::game::call

// timed_contact_attempt.cpp
namespace vs2::game::player {
int32_t attempt_timed_contact_action(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C060920, game::player::attempt_timed_contact_action> ai_attempt_timed_contact_action{};
}  // namespace vs2::game::call

// track_heading.cpp
namespace vs2::game::player {
uint32_t step_heading_to_track(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C064B00, game::player::step_heading_to_track> ai_step_heading_to_track{};
}  // namespace vs2::game::call

// track_intercept.cpp
namespace vs2::game::player {
int32_t track_intercept_point(uint32_t out, uint32_t player, float& outX, float& outZ, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BCA84, game::player::track_intercept_point> ai_track_intercept_point{};
}  // namespace vs2::game::call

// track_side.cpp
namespace vs2::game::player {
int32_t ai_track_side_test(uint32_t record, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C063210, game::player::ai_track_side_test> ai_track_side_test{};
}  // namespace vs2::game::call

// turn_gate.cpp
namespace vs2::game::player {
void turn_gate(uint32_t first, uint32_t second, ContextPointer context);
int32_t turn_gate_kind(uint32_t first, uint32_t second, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07BE44, game::player::turn_gate> ai_turn_gate{};
inline constexpr GameFunction<0x0C07C254, game::player::turn_gate_kind> ai_turn_gate_kind{};
}  // namespace vs2::game::call

// turn_request.cpp
namespace vs2::game::player {
void set_turn_request(camera::CameraRecord& cam,int32_t second,int32_t first);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0793E0, game::player::set_turn_request> ai_set_turn_request{};
}  // namespace vs2::game::call

// turn_toward.cpp
namespace vs2::game::player {
void turn_toward(uint32_t ai, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067C74, game::player::turn_toward> ai_turn_toward{};
}  // namespace vs2::game::call

// type_range.cpp
namespace vs2::game::player {
int32_t other_player_lower_profile(uint32_t player, ContextPointer context);
int32_t type_range_flag(uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05BA00, game::player::other_player_lower_profile> ai_other_player_lower_profile{};
inline constexpr GameFunction<0x0C067F9C, game::player::type_range_flag> ai_type_range_flag{};
}  // namespace vs2::game::call

// wide_option.cpp
namespace vs2::game::player {
int32_t check_wide_option(uint32_t step, uint32_t player, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07F390, game::player::check_wide_option> ai_check_wide_option{};
}  // namespace vs2::game::call

// zone_cell_attempt.cpp
namespace vs2::game::player {
int32_t attempt_zone_cell_action(uint32_t player, uint32_t other, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C060ADC, game::player::attempt_zone_cell_action> ai_attempt_zone_cell_action{};
}  // namespace vs2::game::call

// zone_cell_offset.cpp
namespace vs2::game::player {
void zone_cell_pair_offset(uint32_t player, ActionChoice& out, uint32_t mode, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06263C, game::player::zone_cell_pair_offset> ai_zone_cell_pair_offset{};
}  // namespace vs2::game::call

// zone_entry.cpp
namespace vs2::game::player {
int32_t zone_entry_check(uint32_t player, ContextPointer context);
int32_t keeper_zone_check(uint32_t player, uint32_t partner, ContextPointer context);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C06FCC0, game::player::zone_entry_check> ai_zone_entry_check{};
inline constexpr GameFunction<0x0C06FE5C, game::player::keeper_zone_check> ai_keeper_zone_check{};
}  // namespace vs2::game::call

// index_presets.cpp
namespace vs2::game::player {
void apply_low_index_preset(ActionWord& action);
void apply_high_index_preset(ActionWord& action);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0628AE, game::player::apply_low_index_preset> ai_apply_low_index_preset{};
inline constexpr GameFunction<0x0C062940, game::player::apply_high_index_preset> ai_apply_high_index_preset{};
}  // namespace vs2::game::call
