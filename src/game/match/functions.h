// Functions of src/game/match that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"

// attract_interrupt_reset.cpp
namespace vs2::game::match {
int32_t attract_interrupt_reset(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4FE4, game::match::attract_interrupt_reset> match_attract_interrupt_reset{};
}  // namespace vs2::game::call

// ball_flight.cpp
namespace vs2::game::match {
void ring_update_object_velocity(uint32_t ring, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C072130, game::match::ring_update_object_velocity> match_ring_update_object_velocity{};
}  // namespace vs2::game::call

// ball_out_of_play.cpp
namespace vs2::game::match {
void ball_check_out_of_play(uint32_t ballAddress);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07436C, game::match::ball_check_out_of_play> ball_check_out_of_play{};
}  // namespace vs2::game::call

// ball_rebound.cpp
namespace vs2::game::match {
void ball_rebound_box(uint32_t ball_address, uint32_t kind_argument, float half_width, float height, float depth,
                      ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0735BC, game::match::ball_rebound_box> ball_rebound_box{};
}  // namespace vs2::game::call

// ball_step.cpp
namespace vs2::game::match {
void step_moving_object(ContextPointer context, uint32_t objectAddress);
void replay_snapshot(uint32_t objectAddress);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C072D70, game::match::step_moving_object> match_step_moving_object{};
inline constexpr GameFunction<0x0C073110, game::match::replay_snapshot> match_replay_snapshot_to_ring{};
}  // namespace vs2::game::call

// ball_tracking.cpp
namespace vs2::game::match {
void update_ball_owner(ContextPointer context, uint32_t player);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD91C, game::match::update_ball_owner> team_update_ball_owner{};
}  // namespace vs2::game::call

// banner_text.cpp
namespace vs2::game::match {
void animate_banner_text(ContextPointer context, uint32_t& row, uint32_t stage_two_enabled);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10B0F6, game::match::animate_banner_text> match_animate_banner_text{};
}  // namespace vs2::game::call

// bounce_text.cpp
namespace vs2::game::match {
void vmu_timeline_frame();
void bounce_text_step();
void grow_text_step();
void vmu_text_effect_frame();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10B270, game::match::vmu_timeline_frame> match_vmu_timeline_frame{};
inline constexpr GameFunction<0x0C10B70A, game::match::bounce_text_step> match_bounce_text_step{};
inline constexpr GameFunction<0x0C10B816, game::match::grow_text_step> match_grow_text_step{};
inline constexpr GameFunction<0x0C10B8D8, game::match::vmu_text_effect_frame> match_vmu_text_effect_frame{};
}  // namespace vs2::game::call

// codes.cpp
namespace vs2::game::match {
int32_t code_to_index(uint8_t code);
int32_t related_action_code(int32_t code);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C065722, game::match::code_to_index> map_code_to_index{};
inline constexpr GameFunction<0x0C07096C, game::match::related_action_code> action_code_shift{};
}  // namespace vs2::game::call

// decision_sprites.cpp
namespace vs2::game::match {
void decision_draw_sprites(int32_t kind, int32_t frames, uint32_t flag, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C00D4, game::match::decision_draw_sprites> match_decision_draw_sprites{};
}  // namespace vs2::game::call

// display_state.cpp
namespace vs2::game::match {
void pick_display_state(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10BE36, game::match::pick_display_state> match_pick_display_state{};
}  // namespace vs2::game::call

// end_screen_steps.cpp
namespace vs2::game::match {
void anim_frame_players(ContextPointer context);
uint32_t side_state_check(ContextPointer context);
void next_goal_setup(ContextPointer context);
void noop_hook();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C219A, game::match::anim_frame_players> match_anim_frame_wrapper{};
inline constexpr GameFunction<0x0C0C22B4, game::match::side_state_check> match_side_state_check_stride36{};
inline constexpr GameFunction<0x0C0C3480, game::match::next_goal_setup> match_group_release_slot_update{};
inline constexpr GameFunction<0x0C116B60, game::match::noop_hook> match_noop_hook{};
}  // namespace vs2::game::call

// event_entry_init.cpp
namespace vs2::game::match {
void init_event_entry(uint32_t entry, float x, float y, float z);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C072084, game::match::init_event_entry> match_event_init_entry{};
}  // namespace vs2::game::call

// event_ring.cpp
namespace vs2::game::match {
void event_log_init(ContextPointer context, uint32_t ringAddress, float x, float y, float z);
void begin_track(ContextPointer context, uint32_t ringAddress, float x, float y, float z);
void event_get_xz(uint32_t ringAddress, uint32_t sequence, float& outX, float& outZ);
void event_get_xyz(uint32_t ringAddress, uint32_t sequence, float& outX, float& outY, float& outZ);
void launch(ContextPointer context, uint32_t ringAddress, int32_t owner, uint32_t word, uint32_t angle, float speed,
            float spinA, float spinB);
void event_clear(uint32_t ringAddress, int32_t owner);
float queue_a_head_value1(uint32_t ringAddress);
float queue_a_head_value2(uint32_t ringAddress);
void set_owner(uint32_t ringAddress, int32_t owner);
void ring_frame(uint32_t ringAddress);
void queue_a_push(uint32_t ringAddress, uint32_t sequence);
int32_t queue_a_peek(uint32_t ringAddress, int32_t offset);
int32_t queue_a_lead(uint32_t ringAddress, int32_t offset, float& outX, float& outZ);
int32_t queue_a_find(uint32_t ringAddress, int32_t offset, float& outX, float& outZ);
int32_t queue_b_peek(uint32_t ringAddress, int32_t offset, float& outHeight);
int32_t queue_b_lead(uint32_t ringAddress, int32_t offset, float& outHeight);
int32_t track_sample_at(uint32_t ringAddress, int32_t offset, float& outX, float& outY, float& outZ);
void decay_timers(uint32_t ringAddress);
void clear_timers(uint32_t ringAddress);
void mark_drops(ContextPointer context, uint32_t ringAddress);
void ring_advance(uint32_t ringAddress);
void set_current_words(uint32_t ringAddress, uint32_t word0, uint32_t word1, uint32_t word2);
int32_t time_since_previous(uint32_t ringAddress);
void record_sample(uint32_t ringAddress);
void pick_target(uint32_t ringAddress);
int32_t queue_extend(uint32_t ringAddress, int32_t samples);
void restart_samples(uint32_t ringAddress);
void ring_step(ContextPointer context, uint32_t ringAddress);
void queue_reset(uint32_t ringAddress);
void mark_track(uint32_t ringAddress);
void handle_events(uint32_t ringAddress);
void start_side(ContextPointer context, uint32_t ringAddress, uint32_t side);
void reset_all_events(uint32_t ringAddress);
void reset_events(uint32_t ringAddress);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070B7C, game::match::event_log_init> match_event_log_init{};
inline constexpr GameFunction<0x0C070E30, game::match::begin_track> match_begin_event_track{};
inline constexpr GameFunction<0x0C070F2E, game::match::event_get_xz> match_event_get_xz{};
inline constexpr GameFunction<0x0C070F50, game::match::event_get_xyz> match_event_get_xyz{};
inline constexpr GameFunction<0x0C070FA8, game::match::launch> match_ring_launch{};
inline constexpr GameFunction<0x0C0711A0, game::match::event_clear> match_event_clear{};
inline constexpr GameFunction<0x0C07122A, game::match::queue_a_head_value1> match_queue_a_head_value1{};
inline constexpr GameFunction<0x0C07124C, game::match::queue_a_head_value2> match_queue_a_head_value2{};
inline constexpr GameFunction<0x0C07126E, game::match::set_owner> match_ring_set_owner{};
inline constexpr GameFunction<0x0C071308, game::match::ring_frame> match_ring_frame{};
inline constexpr GameFunction<0x0C07196A, game::match::queue_a_push> match_queue_a_push{};
inline constexpr GameFunction<0x0C0719CE, game::match::queue_a_peek> match_queue_a_peek{};
inline constexpr GameFunction<0x0C071A14, game::match::queue_a_lead> match_queue_a_lead{};
inline constexpr GameFunction<0x0C071A70, game::match::queue_a_find> match_queue_a_find{};
inline constexpr GameFunction<0x0C071B44, game::match::queue_b_peek> match_queue_b_peek{};
inline constexpr GameFunction<0x0C071C10, game::match::queue_b_lead> match_queue_b_lead{};
inline constexpr GameFunction<0x0C071D50, game::match::track_sample_at> match_track_sample_at{};
inline constexpr GameFunction<0x0C071E7C, game::match::decay_timers> match_decay_timers{};
inline constexpr GameFunction<0x0C071E9C, game::match::clear_timers> match_clear_timers{};
inline constexpr GameFunction<0x0C071EB4, game::match::mark_drops> match_ring_mark_drops{};
inline constexpr GameFunction<0x0C071FAC, game::match::ring_advance> match_ring_advance{};
inline constexpr GameFunction<0x0C071FFC, game::match::set_current_words> match_event_set_words{};
inline constexpr GameFunction<0x0C072012, game::match::time_since_previous> match_event_time_delta{};
inline constexpr GameFunction<0x0C07280C, game::match::record_sample> match_ring_record_sample{};
inline constexpr GameFunction<0x0C07290C, game::match::pick_target> match_ring_pick_target{};
inline constexpr GameFunction<0x0C072A3C, game::match::queue_extend> match_queue_extend{};
inline constexpr GameFunction<0x0C072ABC, game::match::restart_samples> match_ring_restart_samples{};
inline constexpr GameFunction<0x0C072AF2, game::match::ring_step> match_ring_step{};
inline constexpr GameFunction<0x0C072BDC, game::match::queue_reset> match_queue_reset{};
inline constexpr GameFunction<0x0C072C90, game::match::mark_track> match_ring_mark_track{};
inline constexpr GameFunction<0x0C072FAE, game::match::handle_events> match_ring_handle_events{};
inline constexpr GameFunction<0x0C07317A, game::match::start_side> match_start_event_side{};
inline constexpr GameFunction<0x0C073450, game::match::reset_all_events> match_ring_reset_all{};
inline constexpr GameFunction<0x0C073494, game::match::reset_events> match_ring_reset_events{};
}  // namespace vs2::game::call

// field_grid.cpp
namespace vs2::game::match {
void cell_lookup_pair(int16_t coordinate, uint8_t& outValue, uint32_t& outOffset);
uint32_t cell_lookup_value(int16_t coordinate);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E1684, game::match::cell_lookup_pair> map_cell_lookup_pair{};
inline constexpr GameFunction<0x0C0E16AA, game::match::cell_lookup_value> map_cell_lookup_value{};
}  // namespace vs2::game::call

// frame.cpp
namespace vs2::game::match {
void state_dispatch(ContextPointer context);
void update_stadium_objects(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4C50, game::match::state_dispatch> match_state_dispatch{};
inline constexpr GameFunction<0x0C0BE244, game::match::update_stadium_objects> match_update_stadium_objects{};
}  // namespace vs2::game::call

// frame_slots_and_clock.cpp
namespace vs2::game::match {
void frame_slots_and_clock(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BDA22, game::match::frame_slots_and_clock> match_frame_slots_and_clock{};
}  // namespace vs2::game::call

// globals.cpp
namespace vs2::game::match {
void clear_slot_flag(uint32_t slot);
void clear_ball_state();
void set_state_bytes(uint32_t mode, uint32_t value1, uint32_t value2, uint32_t value3);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A496A, game::match::clear_slot_flag> match_clear_slot_flag{};
inline constexpr GameFunction<0x0C0B59CC, game::match::clear_ball_state> match_clear_ball_state{};
inline constexpr GameFunction<0x0C0C85FA, game::match::set_state_bytes> match_set_state_bytes{};
}  // namespace vs2::game::call

// goal_build_up.cpp
namespace vs2::game::match {
int32_t goal_score_build_up(uint32_t goal, int32_t points, int32_t assist, int32_t scorer, int32_t shot,
                            ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D8D58, game::match::goal_score_build_up> goal_score_build_up{};
}  // namespace vs2::game::call

// goal_crossing.cpp
namespace vs2::game::match {
int32_t side_can_score(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D1DA0, game::match::side_can_score> match_side_can_score{};
}  // namespace vs2::game::call

// goal_evaluate.cpp
namespace vs2::game::match {
void goal_evaluate_score(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D7848, game::match::goal_evaluate_score> goal_evaluate_score{};
}  // namespace vs2::game::call

// goal_events.cpp
namespace vs2::game::match {
float goal_shot_distance(ContextPointer context, uint32_t record, int32_t index);
float goal_entry_offset(uint32_t record);
int32_t goal_attack_start(ContextPointer context, uint32_t record);
int32_t goal_first_scorer_event_late(uint32_t record);
int32_t goal_other_team_after_scorer(uint32_t record);
int32_t goal_classify_event(ContextPointer context, uint32_t record, int32_t index, int32_t last);
int32_t goal_count_flagged_frames(uint32_t record, int32_t first, int32_t last);
int32_t goal_event_scores(ContextPointer context, uint32_t record, int32_t index);
int32_t goal_event_kind_check(ContextPointer context, uint32_t record, int32_t index);
int32_t goal_count_pass_events(ContextPointer context, uint32_t record);
int32_t goal_score_runs(uint32_t record, float factor);
int32_t goal_event_stays_low(uint32_t record, int32_t index);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D8BB0, game::match::goal_shot_distance> goal_shot_distance{};
inline constexpr GameFunction<0x0C0D8C9C, game::match::goal_entry_offset> goal_entry_offset{};
inline constexpr GameFunction<0x0C0D9704, game::match::goal_attack_start> goal_attack_start{};
inline constexpr GameFunction<0x0C0D97C2, game::match::goal_first_scorer_event_late> goal_first_scorer_event_late{};
inline constexpr GameFunction<0x0C0D9830, game::match::goal_other_team_after_scorer> goal_other_team_after_scorer{};
inline constexpr GameFunction<0x0C0D98C8, game::match::goal_classify_event> goal_classify_event{};
inline constexpr GameFunction<0x0C0D9B38, game::match::goal_count_flagged_frames> goal_count_flagged_frames{};
inline constexpr GameFunction<0x0C0D9BA0, game::match::goal_event_scores> goal_event_scores{};
inline constexpr GameFunction<0x0C0D9CD0, game::match::goal_event_kind_check> goal_event_kind_check{};
inline constexpr GameFunction<0x0C0D9D9E, game::match::goal_count_pass_events> goal_count_pass_events{};
inline constexpr GameFunction<0x0C0D9E56, game::match::goal_score_runs> goal_score_runs{};
inline constexpr GameFunction<0x0C0DA0BE, game::match::goal_event_stays_low> goal_event_stays_low{};
}  // namespace vs2::game::call

// goal_net.cpp
namespace vs2::game::match {
void goal_net_tick(uint32_t net, float depth, float height, float lateral, float depth_step, float height_step,
                   float lateral_step);
void goal_net_update(ContextPointer context);
void goal_net_mark_vertices(uint32_t net, uint32_t positions, int32_t count);
void build_net_edges(ContextPointer context, uint32_t net, float offset_x, float offset_y, float offset_z, float extra);
void goal_net_check_entry(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CBACE, game::match::goal_net_tick> goal_net_tick{};
inline constexpr GameFunction<0x0C0CBB24, game::match::goal_net_update> goal_net_update{};
inline constexpr GameFunction<0x0C0CBDB4, game::match::goal_net_mark_vertices> goal_net_mark_vertices{};
inline constexpr GameFunction<0x0C0CC36C, game::match::build_net_edges> match_build_net_edges{};
inline constexpr GameFunction<0x0C0CC56E, game::match::goal_net_check_entry> goal_net_check_entry{};
}  // namespace vs2::game::call

// goal_net_slots.cpp
namespace vs2::game::match {
void goal_net_update_slots(uint32_t netAddress, float depth, float height, float lateral, float depthStep,
                           float heightStep, float lateralStep, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CB1BE, game::match::goal_net_update_slots> goal_net_update_slots{};
}  // namespace vs2::game::call

// goal_run_points.cpp
namespace vs2::game::match {
int32_t goal_score_run_points(uint32_t goal, int32_t from, int32_t to, float reach);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D9EE8, game::match::goal_score_run_points> goal_score_run_points{};
}  // namespace vs2::game::call

// golden_goal.cpp
namespace vs2::game::match {
uint32_t check_golden_goal(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C7CC0, game::match::check_golden_goal> match_check_golden_goal{};
}  // namespace vs2::game::call

// init.cpp
namespace vs2::game::match {
void init_match(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4ACC, game::match::init_match> match_init{};
}  // namespace vs2::game::call

// kicker_steps.cpp
namespace vs2::game::match {
void send_event_with_timer(uint8_t side, ContextPointer context);
void event_message_init(uint32_t message);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09404C, game::match::send_event_with_timer> match_event_send_with_timer_500{};
inline constexpr GameFunction<0x0C094942, game::match::event_message_init> match_event_message_init{};
}  // namespace vs2::game::call

// levels.cpp
namespace vs2::game::match {
void start_levels(uint32_t record, ContextPointer context);
void state_step(ContextPointer context, uint32_t record);
void goal_crowd_reaction(ContextPointer context, uint32_t side);
void update_balance(ContextPointer context, uint32_t record);
void step_levels(ContextPointer context, uint32_t record);
void step_level_by_state(uint32_t record, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093EBC, game::match::start_levels> match_start_levels{};
inline constexpr GameFunction<0x0C094094, game::match::state_step> match_state_step{};
inline constexpr GameFunction<0x0C094618, game::match::goal_crowd_reaction> match_goal_crowd_reaction{};
inline constexpr GameFunction<0x0C094D98, game::match::update_balance> match_update_balance{};
inline constexpr GameFunction<0x0C094F98, game::match::step_levels> match_step_level_toward_distance{};
inline constexpr GameFunction<0x0C095074, game::match::step_level_by_state> match_step_level_by_state{};
}  // namespace vs2::game::call

// lineup_scene.cpp
namespace vs2::game::match {
int32_t scene_slot_rank(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09824A, game::match::scene_slot_rank> match_scene_byte_read_return{};
}  // namespace vs2::game::call

// main_menu.cpp
namespace vs2::game::match {
void draw_three_entry_panel(ContextPointer context);
void draw_two_entry_panel(ContextPointer context);
void draw_main_menu(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A6CEC, game::match::draw_three_entry_panel> menu_draw_three_entry_panel{};
inline constexpr GameFunction<0x0C0A6E3C, game::match::draw_two_entry_panel> menu_draw_two_entry_panel{};
inline constexpr GameFunction<0x0C0A79D8, game::match::draw_main_menu> menu_main_draw{};
}  // namespace vs2::game::call

// match_calls.cpp
namespace vs2::game::match {
void notify_active_object();
void countdown_sound(uint32_t record);
void send_event_message(uint32_t record);
void reset_message_record(uint32_t record);
void dispatch_state(ContextPointer context);
int32_t slot_timing_ready(uint32_t index);
void init_both_slot_records();
int32_t current_slot_flag_bit8(ContextPointer context);
int32_t current_slot_flag_bit6(ContextPointer context);
void set_play_phase(ContextPointer context, uint32_t phase);
uint32_t call_action_code_1();
void goal_net_reset();
void team_stat_clear_all();
void clear_layer_flags();
void reset_hud_slot_4();
void reset_hud_slot_4();
int32_t phase_code(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C071946, game::match::notify_active_object> match_notify_active_object{};
inline constexpr GameFunction<0x0C0944B4, game::match::countdown_sound> match_countdown_sound{};
inline constexpr GameFunction<0x0C0948D8, game::match::send_event_message> match_send_event_message{};
inline constexpr GameFunction<0x0C09491E, game::match::reset_message_record> match_reset_message_record{};
inline constexpr GameFunction<0x0C0975EC, game::match::dispatch_state> match_dispatch_state{};
inline constexpr GameFunction<0x0C0AB478, game::match::slot_timing_ready> match_slot_timing_ready{};
inline constexpr GameFunction<0x0C0ABC1E, game::match::init_both_slot_records> match_init_both_slot_records{};
inline constexpr GameFunction<0x0C0AD5D8, game::match::current_slot_flag_bit8> match_current_slot_flag_bit8{};
inline constexpr GameFunction<0x0C0AD5F6, game::match::current_slot_flag_bit6> match_current_slot_flag_bit6{};
inline constexpr GameFunction<0x0C0BD8FA, game::match::set_play_phase> match_set_play_phase{};
inline constexpr GameFunction<0x0C0BF41C, game::match::call_action_code_1> match_call_action_code_1{};
inline constexpr GameFunction<0x0C0CB07C, game::match::goal_net_reset> goal_net_reset{};
inline constexpr GameFunction<0x0C0E8926, game::match::team_stat_clear_all> team_stat_clear_all{};
inline constexpr GameFunction<0x0C0E8BD0, game::match::clear_layer_flags> hud_clear_layer_flags{};
inline constexpr GameFunction<0x0C107748, game::match::reset_hud_slot_4> hud_reset_slot_4{};
inline constexpr GameFunction<0x0C10874E, game::match::reset_hud_slot_4> hud_reset_slot_4_alias{};
inline constexpr GameFunction<0x0C113164, game::match::phase_code> match_phase_stat_code{};
}  // namespace vs2::game::call

// match_end_paths.cpp
namespace vs2::game::player {
void reset_motion_fade_tail(camera::CameraRecord& cam);
void reset_motion_turn_limits(camera::CameraRecord& cam);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0775E8, game::player::reset_motion_fade_tail> player_reset_motion_fade_tail{};
inline constexpr GameFunction<0x0C077870, game::player::reset_motion_turn_limits> player_reset_motion_turn_limits{};
}  // namespace vs2::game::call

// match_end_select.cpp
namespace vs2::game::match {
void release_assets_and_switch(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C084876, game::match::release_assets_and_switch> match_release_assets_and_switch{};
}  // namespace vs2::game::call

// match_players.cpp
namespace vs2::game::match {
int32_t track_position(uint32_t track, uint32_t index, float& outputA, float& outputB);
int32_t track_point(uint32_t track, uint32_t index, PointXZ& output);
int32_t position_outside_window(ContextPointer context, uint32_t world, uint32_t team);
void add_score_situation(ContextPointer context, uint32_t team);
void add_score_part(ContextPointer context, uint32_t team);
void reset_player_side_blocks(ContextPointer context);
void replay_restore_positions(ContextPointer context);
void replay_reset_players(ContextPointer context);
int32_t map_cell_flags_at(ContextPointer context, uint32_t team, uint32_t position);
int32_t team_find_nearest_member(ContextPointer context, uint32_t team, uint32_t offset, float x, float z);
int32_t team_find_nearest_excl1(ContextPointer context, uint32_t team, uint32_t first, uint32_t offset, float x,
                                float z);
int32_t team_find_nearest_excl2(ContextPointer context, uint32_t team, uint32_t first, uint32_t second, uint32_t offset,
                                float x, float z);
uint32_t heading_target_angle(ContextPointer context, uint32_t player, uint32_t unusedArgument);
void set_default_heading_window(uint32_t record);
void team_clear_slot_flags(ContextPointer context, uint32_t record);
void team_sync_slot_refs(ContextPointer context, uint32_t record);
int32_t player_rating(ContextPointer context, uint32_t player);
void team_clear_round_flags(ContextPointer context, uint32_t range);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C071DB2, game::match::track_position> match_track_pos{};
inline constexpr GameFunction<0x0C071E08, game::match::track_point> match_track_point{};
inline constexpr GameFunction<0x0C072030, game::match::position_outside_window> match_position_outside_window{};
inline constexpr GameFunction<0x0C0944D0, game::match::add_score_situation> match_add_score_situation{};
inline constexpr GameFunction<0x0C0945D6, game::match::add_score_part> match_add_score_part{};
inline constexpr GameFunction<0x0C0B59EA, game::match::reset_player_side_blocks> match_reset_player_side_blocks{};
inline constexpr GameFunction<0x0C0D18A4, game::match::replay_restore_positions> replay_restore_positions{};
inline constexpr GameFunction<0x0C0D1AC2, game::match::replay_reset_players> replay_reset_players{};
inline constexpr GameFunction<0x0C0E17F2, game::match::map_cell_flags_at> map_cell_flags_at{};
inline constexpr GameFunction<0x0C0E1AA0, game::match::team_find_nearest_member> team_find_nearest_member{};
inline constexpr GameFunction<0x0C0E1B1A, game::match::team_find_nearest_excl1> team_find_nearest_excl1{};
inline constexpr GameFunction<0x0C0E1BA8, game::match::team_find_nearest_excl2> team_find_nearest_excl2{};
inline constexpr GameFunction<0x0C0E3584, game::match::heading_target_angle> player_ease_heading_to_point{};
inline constexpr GameFunction<0x0C0F0C4A, game::match::set_default_heading_window> player_set_default_heading_window{};
inline constexpr GameFunction<0x0C0F0C58, game::match::team_clear_slot_flags> team_clear_slot_flags{};
inline constexpr GameFunction<0x0C0F130C, game::match::team_sync_slot_refs> team_sync_slot_refs{};
inline constexpr GameFunction<0x0C0F7D46, game::match::player_rating> match_player_rating{};
inline constexpr GameFunction<0x0C0FF0E8, game::match::team_clear_round_flags> team_clear_round_flags{};
}  // namespace vs2::game::call

// match_setup.cpp
namespace vs2::game::match {
void match_setup(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C096F1C, game::match::match_setup> match_setup{};
}  // namespace vs2::game::call

// match_slots.cpp
namespace vs2::game::match {
void slot_transition_apply(ContextPointer context, uint32_t side, uint32_t flag);
int32_t sides_state_pair(ContextPointer context);
int32_t slot_timing_check(ContextPointer context, uint32_t index, uint32_t selector);
void init_slot_record(ContextPointer context, uint32_t index);
void inc_team_counter(ContextPointer context, uint32_t team);
int32_t begin_side_turn(ContextPointer context, uint32_t side);
int32_t finish_side_game(ContextPointer context, uint32_t side);
void close_current_side_game(uint32_t single, ContextPointer context);
int32_t close_side_session(ContextPointer context, uint32_t side);
int32_t set_slot_value(ContextPointer context, uint32_t index, uint32_t value);
void update_slot_roles(ContextPointer context, uint32_t pad);
int32_t slot_state_allows(ContextPointer context, uint32_t side, uint32_t wanted);
void settle_slot_transitions(ContextPointer context, uint32_t side);
int32_t slot_can_act(ContextPointer context, uint32_t index);
int32_t get_slot_state(ContextPointer context, uint32_t slotIndex);
void cache_slot_states(ContextPointer context);
void update_slot_offsets(ContextPointer context);
int32_t goal_is_clear_to_score(ContextPointer context);
int32_t clamp_slot_index(ContextPointer context);
void swap_team_leader(ContextPointer context);
void set_slot_field_36(ContextPointer context, uint32_t index, uint32_t value);
int32_t slot_flag_check(ContextPointer context);
void slot_is_hold(ContextPointer context, uint32_t index);
void apply_side_setting_bits(uint32_t settings, uint32_t side, ContextPointer context);
void team_stat_set_01(uint32_t first, uint32_t second, ContextPointer context);
void team_stat_inc_02(ContextPointer context, uint32_t index);
void team_stat_add_10(ContextPointer context, uint32_t index, uint32_t amount);
void team_stat_inc_04(ContextPointer context, uint32_t index);
void team_calc_possession_pct(ContextPointer context, uint32_t team);
int32_t second_side_won(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085A8C, game::match::slot_transition_apply> match_slot_transition_apply{};
inline constexpr GameFunction<0x0C094848, game::match::sides_state_pair> match_sides_state_pair{};
inline constexpr GameFunction<0x0C0AB4B4, game::match::slot_timing_check> match_slot_timing_check{};
inline constexpr GameFunction<0x0C0ABC3A, game::match::init_slot_record> match_init_slot_record{};
inline constexpr GameFunction<0x0C0ABD48, game::match::inc_team_counter> match_inc_team_counter{};
inline constexpr GameFunction<0x0C0ABD80, game::match::begin_side_turn> match_begin_side_turn{};
inline constexpr GameFunction<0x0C0ABE58, game::match::finish_side_game> match_finish_side_game{};
inline constexpr GameFunction<0x0C0ABF14, game::match::close_current_side_game> match_close_current_side_game{};
inline constexpr GameFunction<0x0C0ABFB4, game::match::close_side_session> match_close_side_session{};
inline constexpr GameFunction<0x0C0AC1FC, game::match::set_slot_value> match_set_slot_value{};
inline constexpr GameFunction<0x0C0AC22C, game::match::update_slot_roles> match_update_slot_roles{};
inline constexpr GameFunction<0x0C0AC48A, game::match::slot_state_allows> match_slot_state_allows{};
inline constexpr GameFunction<0x0C0AC5B4, game::match::settle_slot_transitions> match_settle_slot_transitions{};
inline constexpr GameFunction<0x0C0AC6E4, game::match::slot_can_act> match_slot_can_act{};
inline constexpr GameFunction<0x0C0AC750, game::match::get_slot_state> match_get_slot_state{};
inline constexpr GameFunction<0x0C0AC798, game::match::cache_slot_states> match_cache_slot_states{};
inline constexpr GameFunction<0x0C0AC7DC, game::match::update_slot_offsets> match_update_slot_offsets{};
inline constexpr GameFunction<0x0C0ACD7C, game::match::goal_is_clear_to_score> goal_is_clear_to_score{};
inline constexpr GameFunction<0x0C0ACDA0, game::match::clamp_slot_index> match_clamp_slot_index{};
inline constexpr GameFunction<0x0C0AD224, game::match::swap_team_leader> match_swap_team_leader{};
inline constexpr GameFunction<0x0C0AD2F4, game::match::set_slot_field_36> match_set_slot_field_36{};
inline constexpr GameFunction<0x0C0AD3D6, game::match::slot_flag_check> match_slot_flag_check{};
inline constexpr GameFunction<0x0C0AD632, game::match::slot_is_hold> match_slot_is_hold{};
inline constexpr GameFunction<0x0C0D1EFC, game::match::apply_side_setting_bits> match_apply_side_setting_bits{};
inline constexpr GameFunction<0x0C0E8820, game::match::team_stat_set_01> team_stat_set_01{};
inline constexpr GameFunction<0x0C0E883E, game::match::team_stat_inc_02> team_stat_inc_02{};
inline constexpr GameFunction<0x0C0E88A4, game::match::team_stat_add_10> team_stat_add_10{};
inline constexpr GameFunction<0x0C0E88FE, game::match::team_stat_inc_04> team_stat_inc_04{};
inline constexpr GameFunction<0x0C0E8A34, game::match::team_calc_possession_pct> team_calc_possession_pct{};
inline constexpr GameFunction<0x0C0E9B1A, game::match::second_side_won> match_second_side_won{};
}  // namespace vs2::game::call

// match_small_steps.cpp
namespace vs2::game::match {
void finish_state_block(ContextPointer context);
void copy_side_byte_to_slot(ContextPointer context);
void draw_active_object_unit(uint32_t object, ContextPointer context);
uint32_t alloc_sprite_layer(uint32_t layer, uint32_t x, uint32_t row, uint32_t column);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ABCF4, game::match::finish_state_block> match_finish_state_block{};
inline constexpr GameFunction<0x0C0C84FC, game::match::copy_side_byte_to_slot> match_copy_side_byte_to_slot{};
inline constexpr GameFunction<0x0C0CBFAE, game::match::draw_active_object_unit> match_draw_active_object_unit{};
inline constexpr GameFunction<0x0C109730, game::match::alloc_sprite_layer> match_alloc_sprite_layer{};
}  // namespace vs2::game::call

// match_start_end_steps.cpp
namespace vs2::game::match {
void init_slot_and_clear_flags(uint32_t block, ContextPointer context);
int32_t level_session_step(ContextPointer context);
uint32_t init_menu_table(uint32_t entry, uint32_t value, uint32_t flag, ContextPointer context);
void noop_hook_2();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C084A88, game::match::init_slot_and_clear_flags> match_init_slot_and_clear_flags{};
inline constexpr GameFunction<0x0C0AC19C, game::match::level_session_step> match_level_session_step{};
inline constexpr GameFunction<0x0C0FEFCA, game::match::init_menu_table> match_init_menu_table{};
inline constexpr GameFunction<0x0C116BE0, game::match::noop_hook_2> match_noop_hook_2{};
}  // namespace vs2::game::call

// match_state_checks.cpp
namespace vs2::game::match {
void stat_record_kind_count(ContextPointer context, int32_t kind);
void match_check_pos_cond(ContextPointer context);
void mode_transition(ContextPointer context, uint32_t mode);
void update_side_balances(ContextPointer context);
void counter_reset_check(ContextPointer context);
int32_t read_side_values(ContextPointer context, int32_t& first, int32_t& second);
void late_lead_check(ContextPointer context);
int32_t check_play_situation(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C076E1E, game::match::stat_record_kind_count> stat_record_kind_count{};
inline constexpr GameFunction<0x0C093D24, game::match::match_check_pos_cond> match_check_pos_cond{};
inline constexpr GameFunction<0x0C094EC4, game::match::mode_transition> match_mode_transition{};
inline constexpr GameFunction<0x0C0ACBC0, game::match::update_side_balances> match_update_side_balances{};
inline constexpr GameFunction<0x0C0BB2B8, game::match::counter_reset_check> match_counter_reset_check{};
inline constexpr GameFunction<0x0C0BE3C0, game::match::read_side_values> match_read_side_values{};
inline constexpr GameFunction<0x0C0BEE80, game::match::late_lead_check> match_late_lead_check{};
inline constexpr GameFunction<0x0C0C7E40, game::match::check_play_situation> match_check_play_situation{};
}  // namespace vs2::game::call

// menu_cursor.cpp
namespace vs2::game::match {
void step_menu_cursor(ContextPointer context, uint32_t pad_select, int32_t count);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10DDBA, game::match::step_menu_cursor> menu_cursor_vertical_step{};
}  // namespace vs2::game::call

// menu_fade.cpp
namespace vs2::game::match {
void menu_draw_main(ContextPointer context);
void menu_fade_out_step(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A6A40, game::match::menu_draw_main> menu_draw_main{};
inline constexpr GameFunction<0x0C0A78FA, game::match::menu_fade_out_step> menu_fade_out_step{};
}  // namespace vs2::game::call

// menu_steps.cpp
namespace vs2::game::match {
void menu_options_step(ContextPointer context);
void menu_cursor_step(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11050E, game::match::menu_options_step> match_menu_options_step{};
inline constexpr GameFunction<0x0C110668, game::match::menu_cursor_step> match_menu_cursor_step{};
}  // namespace vs2::game::call

// option_handle_clear.cpp
namespace vs2::game::match {
int32_t clear_option_handle();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023D16, game::match::clear_option_handle> option_clear_handle{};
}  // namespace vs2::game::call

// option_rows.cpp
namespace vs2::game::match {
int32_t option_row_change(uint32_t pad, uint32_t row, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10FA20, game::match::option_row_change> menu_option_row_change{};
}  // namespace vs2::game::call

// options.cpp
namespace vs2::game::match {
int32_t set_option_handle(uint32_t handle);
int32_t read_config_flag(int32_t& out);
int32_t read_language(int32_t& out);
void pack_option_flags();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023D04, game::match::set_option_handle> option_set_handle{};
inline constexpr GameFunction<0x0C023D56, game::match::read_config_flag> option_read_flag_7e{};
inline constexpr GameFunction<0x0C023DD4, game::match::read_language> option_read_language{};
inline constexpr GameFunction<0x0C119102, game::match::pack_option_flags> option_pack_flags{};
}  // namespace vs2::game::call

// options_menu.cpp
namespace vs2::game::match {
int32_t options_menu_step(ContextPointer context, uint32_t pad);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C110218, game::match::options_menu_step> menu_options_step{};
}  // namespace vs2::game::call

// out_of_play.cpp
namespace vs2::game::match {
void check_ball_out_of_play(ContextPointer context, uint32_t worldAddress);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07321C, game::match::check_ball_out_of_play> match_check_ball_out_of_play{};
}  // namespace vs2::game::call

// penalty_shootout.cpp
namespace vs2::game::match {
void report_shootout_result(ContextPointer context);
void pk_shootout_pick_kicker(uint32_t record, ContextPointer context);
void pk_shootout_draw_marks(uint32_t team, uint32_t index, uint32_t mark);
void pk_shootout_update_display(uint32_t record, int32_t frames);
int32_t pk_shootout_record_kick(uint32_t record, ContextPointer context);
void pk_shootout_settle_result(uint32_t record, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C67FC, game::match::report_shootout_result> pk_shootout_report_result{};
inline constexpr GameFunction<0x0C0F168A, game::match::pk_shootout_pick_kicker> pk_shootout_pick_kicker{};
inline constexpr GameFunction<0x0C0F4C46, game::match::pk_shootout_draw_marks> pk_shootout_draw_marks{};
inline constexpr GameFunction<0x0C0F4DC8, game::match::pk_shootout_update_display> pk_shootout_update_display{};
inline constexpr GameFunction<0x0C0F4E38, game::match::pk_shootout_record_kick> pk_shootout_record_kick{};
inline constexpr GameFunction<0x0C0F5058, game::match::pk_shootout_settle_result> pk_shootout_settle_result{};
}  // namespace vs2::game::call

// period_reset_steps.cpp
namespace vs2::game::match {
void start_level_reset(ContextPointer context, uint32_t record);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093F68, game::match::start_level_reset> match_start_level_reset{};
}  // namespace vs2::game::call

// phase_codes.cpp
namespace vs2::game::match {
int32_t mode_setting_a(ContextPointer context);
int32_t mode_setting_c(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1130EE, game::match::mode_setting_a> match_mode_setting_column3{};
inline constexpr GameFunction<0x0C1131AE, game::match::mode_setting_c> match_mode_setting_column2{};
}  // namespace vs2::game::call

// phase_steps.cpp
namespace vs2::game::match {
void set_mode(ContextPointer context, uint32_t mode);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A4A48, game::match::set_mode> match_set_phase{};
}  // namespace vs2::game::call

// players_frame.cpp
namespace vs2::game::match {
void update_players_frame(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08D21E, game::match::update_players_frame> match_players_frame_update{};
}  // namespace vs2::game::call

// record_ops.cpp
namespace vs2::game::match {
void side_pair(ContextPointer context, uint32_t value, uint32_t& firstOut, uint32_t& secondOut);
void init_state_block(ContextPointer context);
void update_side_rating(ContextPointer context, uint32_t sideArgument);
float slot_ratio_16(ContextPointer context, uint32_t slotIndex);
float slot_ratio_17(ContextPointer context, uint32_t slotIndex);
int32_t active_side_ready(ContextPointer context);
void randomize_timer(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ABBA0, game::match::side_pair> match_side_pair{};
inline constexpr GameFunction<0x0C0ABC8A, game::match::init_state_block> match_init_state_block{};
inline constexpr GameFunction<0x0C0AC908, game::match::update_side_rating> match_update_side_rating{};
inline constexpr GameFunction<0x0C0AD268, game::match::slot_ratio_16> match_slot_ratio_16{};
inline constexpr GameFunction<0x0C0AD2AE, game::match::slot_ratio_17> match_slot_ratio_17{};
inline constexpr GameFunction<0x0C0AD388, game::match::active_side_ready> match_active_side_ready{};
inline constexpr GameFunction<0x0C0AD42A, game::match::randomize_timer> match_randomize_timer{};
}  // namespace vs2::game::call

// record_slots_init.cpp
namespace vs2::game::match {
void record_init_with_slots(uint32_t record);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09A9F4, game::match::record_init_with_slots> match_record_init_with_slots{};
}  // namespace vs2::game::call

// replay.cpp
namespace vs2::game::match {
void replay_reset();
void replay_begin(ContextPointer context);
void replay_record_frame(ContextPointer context);
uint32_t replay_record_address(uint32_t kind, int32_t frame);
void replay_copy_goal_record(int32_t to, int32_t from);
void replay_note_touch(ContextPointer context, uint32_t touch);
void replay_commit_note(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CDAF6, game::match::replay_reset> replay_reset{};
inline constexpr GameFunction<0x0C0CDB64, game::match::replay_begin> replay_begin{};
inline constexpr GameFunction<0x0C0CDBAC, game::match::replay_record_frame> replay_record_frame{};
inline constexpr GameFunction<0x0C0D1B8C, game::match::replay_record_address> replay_record_address{};
inline constexpr GameFunction<0x0C0D1C1A, game::match::replay_copy_goal_record> replay_copy_goal_record{};
inline constexpr GameFunction<0x0C0D77C4, game::match::replay_note_touch> replay_note_touch{};
inline constexpr GameFunction<0x0C0D77DE, game::match::replay_commit_note> replay_commit_note{};
}  // namespace vs2::game::call

// replay_goal_record.cpp
namespace vs2::game::match {
void replay_build_goal_record(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CE7A8, game::match::replay_build_goal_record> replay_build_goal_record{};
}  // namespace vs2::game::call

// replay_note.cpp
namespace vs2::game::match {
void replay_note_init();
void replay_note_check_ball_limit(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D7754, game::match::replay_note_init> replay_note_init{};
inline constexpr GameFunction<0x0C0D777E, game::match::replay_note_check_ball_limit> replay_note_check_ball_limit{};
}  // namespace vs2::game::call

// replay_plain_goal_record.cpp
namespace vs2::game::match {
int32_t replay_build_plain_goal_record(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CE3A8, game::match::replay_build_plain_goal_record> replay_build_plain_goal_record{};
}  // namespace vs2::game::call

// replay_playback.cpp
namespace vs2::game::match {
uint32_t replay_start_goal_playback(ContextPointer context, uint32_t restore, uint32_t index, uint32_t window);
uint32_t replay_playback_step(ContextPointer context);
void prepare_goal_replays(ContextPointer context);
int32_t replay_goals_step();
int32_t play_next_goal_record(int32_t first, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D0038, game::match::replay_start_goal_playback> replay_start_goal_playback{};
inline constexpr GameFunction<0x0C0D0380, game::match::replay_playback_step> replay_playback_step{};
inline constexpr GameFunction<0x0C0D05DA, game::match::prepare_goal_replays> replay_prepare_goal_replays{};
inline constexpr GameFunction<0x0C0D06E4, game::match::replay_goals_step> replay_goals_step{};
inline constexpr GameFunction<0x0C0D0706, game::match::play_next_goal_record> replay_play_next_goal_record{};
}  // namespace vs2::game::call

// replay_read_records.cpp
namespace vs2::game::match {
void replay_read_records_step(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CDC92, game::match::replay_read_records_step> replay_read_records_step{};
}  // namespace vs2::game::call

// replay_records.cpp
namespace vs2::game::match {
void replay_read_kind1_record(int32_t frame, int32_t fraction);
void replay_restore_ball(ContextPointer context, uint32_t new_track);
void replay_read_kind3_record(ContextPointer context, int32_t frame, int32_t fraction);
uint32_t replay_read_kind4_record(ContextPointer context, int32_t frame);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D09F8, game::match::replay_read_kind1_record> replay_read_kind1_record{};
inline constexpr GameFunction<0x0C0D0BE0, game::match::replay_restore_ball> replay_restore_ball{};
inline constexpr GameFunction<0x0C0D1696, game::match::replay_read_kind3_record> replay_read_kind3_record{};
inline constexpr GameFunction<0x0C0D19EC, game::match::replay_read_kind4_record> replay_read_kind4_record{};
}  // namespace vs2::game::call

// replay_slots.cpp
namespace vs2::game::match {
void read_player_frame(ContextPointer context, int32_t frame, uint32_t fraction);
void apply_players(ContextPointer context, int32_t mode, uint32_t time);
void apply_slot(ContextPointer context, uint32_t time, uint32_t index);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0D0EF6, game::match::read_player_frame> replay_read_player_frame{};
inline constexpr GameFunction<0x0C0D113C, game::match::apply_players> match_replay_apply_players{};
inline constexpr GameFunction<0x0C0D122C, game::match::apply_slot> match_replay_apply_slot{};
}  // namespace vs2::game::call

// reset.cpp
namespace vs2::game::match {
void reset_kickoff_state(ContextPointer context);
void reset_game_state();
int32_t reset_state(ContextPointer context);
void reset_match_vars(uint8_t full);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD924, game::match::reset_kickoff_state> match_reset_kickoff_state{};
inline constexpr GameFunction<0x0C10AA64, game::match::reset_game_state> match_reset_game_state{};
inline constexpr GameFunction<0x0C115660, game::match::reset_state> match_reset_state{};
inline constexpr GameFunction<0x0C11904C, game::match::reset_match_vars> match_reset_vars{};
}  // namespace vs2::game::call

// restart_players.cpp
namespace vs2::game::match {
void reset_players_for_restart(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C8550, game::match::reset_players_for_restart> match_player_reset_and_event_setup{};
}  // namespace vs2::game::call

// restart_setup.cpp
namespace vs2::game::match {
void setup_restart(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C816E, game::match::setup_restart> match_setup_restart{};
}  // namespace vs2::game::call

// result_sequence.cpp
namespace vs2::game::match {
void load_result_sound(uint32_t sound);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C6CC4, game::match::load_result_sound> snd_load_result_jingle{};
}  // namespace vs2::game::call

// ring_anchor.cpp
namespace vs2::game::match {
void restart_ring_weighted(ContextPointer context, uint32_t record, uint32_t object, float weight);
int32_t blend_and_compare_slots(ContextPointer context, uint32_t /*unused*/, uint32_t object);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067618, game::match::restart_ring_weighted> match_restart_ring_weighted{};
inline constexpr GameFunction<0x0C067C40, game::match::blend_and_compare_slots> match_blend_and_compare_slots{};
}  // namespace vs2::game::call

// ring_begin.cpp
namespace vs2::game::match {
void match_restart_ring_at_midpoint(uint32_t player, uint32_t source, ContextPointer context);
void begin_at_point(uint32_t ring, float x, float y, float z);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067570, game::match::match_restart_ring_at_midpoint> match_restart_ring_at_midpoint{};
inline constexpr GameFunction<0x0C070C16, game::match::begin_at_point> match_ring_begin_at_point{};
}  // namespace vs2::game::call

// ring_draw.cpp
namespace vs2::game::match {
void draw_object_models(uint32_t ring, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C071406, game::match::draw_object_models> match_ring_draw_object_models{};
}  // namespace vs2::game::call

// ring_pose_point.cpp
namespace vs2::game::match {
void player_apply_pose_xform(uint32_t player, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BB88C, game::match::player_apply_pose_xform> player_apply_pose_xform{};
}  // namespace vs2::game::call

// ring_reset_keep.cpp
namespace vs2::game::match {
void ring_reset_keep_event_words(uint32_t ring, float x, float y, float z);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070ED6, game::match::ring_reset_keep_event_words> match_ring_reset_keep_event_words{};
}  // namespace vs2::game::call

// ring_restart_side.cpp
namespace vs2::game::match {
void ring_restart_at_side_point(uint32_t record, uint32_t player, int32_t mode, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C067778, game::match::ring_restart_at_side_point> match_ring_restart_at_side_point{};
}  // namespace vs2::game::call

// scene_slots.cpp
namespace vs2::game::match {
uint32_t slot_sprite_code(uint32_t slot);
uint32_t fill_slot_records(uint32_t slot);
void free_sprite_18403();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AB87C, game::match::slot_sprite_code> hud_slot_sprite_index_set{};
inline constexpr GameFunction<0x0C0AB8F2, game::match::fill_slot_records> match_slot_record_fill{};
inline constexpr GameFunction<0x0C0E9D4C, game::match::free_sprite_18403> hud_free_sprite_18403{};
}  // namespace vs2::game::call

// scene_small_steps.cpp
namespace vs2::game::match {
void reset_message_fields(uint32_t record);
void reset_requested_slots();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C094904, game::match::reset_message_fields> match_reset_message_fields{};
inline constexpr GameFunction<0x0C0A83FE, game::match::reset_requested_slots> match_substate_continuation{};
}  // namespace vs2::game::call

// side_controller.cpp
namespace vs2::game::match {
void side_controller_class(int32_t side);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C085CD8, game::match::side_controller_class> side_controller_class{};
}  // namespace vs2::game::call

// side_input.cpp
namespace vs2::game::match {
void check_kickoff_press(ContextPointer context);
int32_t check_side_buttons(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09A794, game::match::check_kickoff_press> match_check_kickoff_press{};
inline constexpr GameFunction<0x0C0A8462, game::match::check_side_buttons> match_check_side_buttons{};
}  // namespace vs2::game::call

// side_tier.cpp
namespace vs2::game::match {
int32_t side_tier_changed(ContextPointer context, uint32_t sideArgument);
void pick_active_slot(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ACDF4, game::match::side_tier_changed> match_side_tier_changed{};
inline constexpr GameFunction<0x0C0AD494, game::match::pick_active_slot> match_pick_active_slot{};
}  // namespace vs2::game::call

// slot_table.cpp
namespace vs2::game::match {
int32_t slot_table_insert(uint32_t slot, uint32_t descriptor);
void slot_table_clear(uint32_t slot);
void slot_table_clear_range(uint32_t block, uint32_t first);
void slot_table_insert_range(uint32_t block, uint32_t first);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1158B8, game::match::slot_table_insert> slot_table_insert{};
inline constexpr GameFunction<0x0C1158E6, game::match::slot_table_clear> slot_table_clear{};
inline constexpr GameFunction<0x0C116684, game::match::slot_table_clear_range> slot_table_clear_range{};
inline constexpr GameFunction<0x0C1168AC, game::match::slot_table_insert_range> slot_table_insert_range{};
}  // namespace vs2::game::call

// state_hooks.cpp
namespace vs2::game::match {
void reset_record(ContextPointer context, uint32_t record);
void raise_counter(ContextPointer context, uint32_t record, int32_t value);
void pick_event_delay(uint32_t record);
void undo_match_setup(ContextPointer context);
void begin_pressed_team_events();
void enter_title_scene(ContextPointer context);
int32_t kicker_code(ContextPointer context, uint32_t player);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093E5A, game::match::reset_record> match_reset_record_block{};
inline constexpr GameFunction<0x0C094474, game::match::raise_counter> match_raise_counter{};
inline constexpr GameFunction<0x0C094D26, game::match::pick_event_delay> match_pick_event_delay{};
inline constexpr GameFunction<0x0C097610, game::match::undo_match_setup> match_undo_setup{};
inline constexpr GameFunction<0x0C0A8430, game::match::begin_pressed_team_events> match_begin_pressed_team_events{};
inline constexpr GameFunction<0x0C0A8500, game::match::enter_title_scene> match_enter_attract_scene{};
inline constexpr GameFunction<0x0C0BB3DE, game::match::kicker_code> match_kicker_code{};
}  // namespace vs2::game::call

// stats.cpp
namespace vs2::game::match {
void count_pair(uint8_t first, uint8_t second);
void record_duration(uint32_t duration);
void record_session(ContextPointer context, uint32_t side);
void add_totals(uint32_t amount1, uint32_t amount2);
void clear_team_stats(uint32_t team);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C076C5C, game::match::count_pair> stat_count_pair{};
inline constexpr GameFunction<0x0C076CB4, game::match::record_duration> stat_record_duration{};
inline constexpr GameFunction<0x0C076CFE, game::match::record_session> stat_record_session{};
inline constexpr GameFunction<0x0C076E0A, game::match::add_totals> stat_add_totals{};
inline constexpr GameFunction<0x0C0E8930, game::match::clear_team_stats> team_stat_clear_one_team{};
}  // namespace vs2::game::call

// switch_sides.cpp
namespace vs2::game::match {
void match_switch_sides(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0BD6D4, game::match::match_switch_sides> match_switch_sides{};
}  // namespace vs2::game::call

// table_setup.cpp
namespace vs2::game::match {
void match_draw_setup(uint32_t record, ContextPointer context);
void slot_table_release();
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C07FAB4, game::match::match_draw_setup> match_shuffle_table_37{};
inline constexpr GameFunction<0x0C116AA2, game::match::slot_table_release> slot_table_release{};
}  // namespace vs2::game::call

// team.cpp
namespace vs2::game::match {
void stat_record_goal_time(ContextPointer context, uint32_t side);
void stat_record_time(ContextPointer context, uint32_t team);
void clear_slot_arrays(uint32_t record);
void init_competition_record(uint32_t recordAddress);
void play_bracket_round(ContextPointer context, uint32_t recordAddress);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E85A4, game::match::stat_record_goal_time> team_stat_record_goal_time{};
inline constexpr GameFunction<0x0C0E8968, game::match::stat_record_time> team_stat_record_time{};
inline constexpr GameFunction<0x0C0F295C, game::match::clear_slot_arrays> team_clear_slot_arrays{};
inline constexpr GameFunction<0x0C108648, game::match::init_competition_record> team_init_competition_record{};
inline constexpr GameFunction<0x0C108D46, game::match::play_bracket_round> competition_play_bracket_round{};
}  // namespace vs2::game::call

// team_dispatch.cpp
namespace vs2::game::match {
void request_indexed_action(int32_t index, uint32_t owner);
void pair_for_duel(uint32_t first, uint32_t second, ContextPointer context);
void team_dispatch_by_mode(ContextPointer context, uint32_t selection, uint32_t side);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0B7B92, game::match::request_indexed_action> ball_request_indexed_action{};
inline constexpr GameFunction<0x0C0B7F66, game::match::pair_for_duel> match_pair_for_duel{};
inline constexpr GameFunction<0x0C104F60, game::match::team_dispatch_by_mode> team_dispatch_by_mode{};
}  // namespace vs2::game::call

// team_frame.cpp
namespace vs2::game::match {
float action_code_value(uint32_t code);
void team_frame_update(ContextPointer context, uint32_t team);
void reset_team_selection_a(ContextPointer context, uint32_t selection);
void reset_team_selection_b(ContextPointer context, uint32_t selection);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C070A22, game::match::action_code_value> match_action_code_value{};
inline constexpr GameFunction<0x0C0FF0B8, game::match::team_frame_update> match_team_frame_update{};
inline constexpr GameFunction<0x0C1028D8, game::match::reset_team_selection_a> match_reset_team_selection_first_queue{};
inline constexpr GameFunction<0x0C104C20, game::match::reset_team_selection_b> match_reset_team_selection_second_queue{};
}  // namespace vs2::game::call

// team_init.cpp
namespace vs2::game::match {
void team_init_match_stats(uint32_t team, ContextPointer context);
void team_init_ratings(uint32_t team, ContextPointer context);
void team_init_colors(uint32_t team);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E8588, game::match::team_init_match_stats> team_init_match_stats{};
inline constexpr GameFunction<0x0C0E8A82, game::match::team_init_ratings> team_init_ratings{};
inline constexpr GameFunction<0x0C0E8B1A, game::match::team_init_colors> team_init_colors{};
}  // namespace vs2::game::call

// team_loops.cpp
namespace vs2::game::match {
void update_player_float_pairs(ContextPointer context, uint32_t request);
void clear_pending_roles(ContextPointer context, uint32_t team);
void build_status_lines(ContextPointer context, uint32_t team);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F518A, game::match::update_player_float_pairs> team_update_player_float_pairs{};
inline constexpr GameFunction<0x0C0FDDF0, game::match::clear_pending_roles> team_clear_pending_roles{};
inline constexpr GameFunction<0x0C0FEF96, game::match::build_status_lines> team_build_status_lines{};
}  // namespace vs2::game::call

// team_reset.cpp
namespace vs2::game::match {
void init_team_side(uint32_t team, uint32_t side, ContextPointer context);
void reset_team_counters(uint32_t team, ContextPointer context);
void reset_team_markers(uint32_t team, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0FD538, game::match::init_team_side> team_init_side{};
inline constexpr GameFunction<0x0C0FD752, game::match::reset_team_counters> team_reset_counters{};
inline constexpr GameFunction<0x0C0FD7CE, game::match::reset_team_markers> team_reset_markers{};
}  // namespace vs2::game::call

// team_scan.cpp
namespace vs2::game::match {
int32_t team_nearest_member_excluding(ContextPointer context, uint32_t team, int32_t first, int32_t second,
                                      int32_t third, float x, float z, int32_t fourth, int8_t startOffset);
int32_t team_any_in_cone(ContextPointer context, uint32_t asker, uint32_t team, uint32_t heading, float near_limit,
                         float far_limit, float max_offset);
uint32_t team_nearest_in_cone(ContextPointer context, uint32_t asker, uint32_t team, uint32_t heading, float near_limit,
                              float far_limit, float max_offset);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E1C2E, game::match::team_nearest_member_excluding> team_nearest_member_excluding{};
inline constexpr GameFunction<0x0C0E4C8A, game::match::team_any_in_cone> team_any_in_cone{};
inline constexpr GameFunction<0x0C0E4D5C, game::match::team_nearest_in_cone> team_nearest_in_cone{};
}  // namespace vs2::game::call

// time_up_countdown.cpp
namespace vs2::game::match {
void time_up_countdown(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C5BC0, game::match::time_up_countdown> match_time_up_countdown{};
}  // namespace vs2::game::call

// time_up_steps.cpp
namespace vs2::game::match {
void time_up_step(ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0C59F2, game::match::time_up_step> match_time_up_step{};
}  // namespace vs2::game::call

// venue_sound.cpp
namespace vs2::game::match {
void start_class_sounds(uint32_t index);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093D5E, game::match::start_class_sounds> snd_start_class_sounds{};
}  // namespace vs2::game::call

// vmu_dissolve.cpp
namespace vs2::game::match {
void vmu_screen_dissolve(uint32_t block, uint32_t screen, uint32_t step, uint32_t disappearing);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10C73E, game::match::vmu_screen_dissolve> vmu_screen_dissolve{};
}  // namespace vs2::game::call

// vmu_match_screen.cpp
namespace vs2::game::match {
void vmu_match_screen(ContextPointer context, uint32_t screen);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10BFF0, game::match::vmu_match_screen> match_pair_metric_fill{};
}  // namespace vs2::game::call

// vmu_score_digits.cpp
namespace vs2::game::match {
void match_vmu_banner_digits(uint32_t frame, ContextPointer context);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10AC64, game::match::match_vmu_banner_digits> match_vmu_banner_digits{};
}  // namespace vs2::game::call

// vmu_screen.cpp
namespace vs2::game::match {
void vmu_select_screen(ContextPointer context, uint32_t phase, uint32_t subMode, uint32_t event);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10AABC, game::match::vmu_select_screen> match_vmu_select_screen{};
}  // namespace vs2::game::call

// event_ring.cpp
namespace vs2::game::match {
void set_current_position(uint32_t ringAddress, float x, float y, float z);
}  // namespace vs2::game::match
namespace vs2::game::call {
inline constexpr GameFunction<0x0C071FE2, game::match::set_current_position> match_event_set_position{};
}  // namespace vs2::game::call
