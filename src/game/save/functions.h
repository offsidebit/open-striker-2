// Functions of src/game/save that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// backup_file_image.cpp
namespace vs2::game::save {
int32_t vmu_make_backup_file_image(uint32_t image, uint32_t info_address);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0233C0, game::save::vmu_make_backup_file_image> vmu_make_backup_file_image{};
}  // namespace vs2::game::call

// checksum.cpp
namespace vs2::game::save {
uint32_t checksum_compute();
int checksum_verify();
int checksum_matches_loaded();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11DD38, game::save::checksum_compute> save_checksum_compute{};
inline constexpr GameFunction<0x0C11DD78, game::save::checksum_verify> save_checksum_verify{};
inline constexpr GameFunction<0x0C11DD9E, game::save::checksum_matches_loaded> save_check_valid{};
}  // namespace vs2::game::call

// choice_dialog.cpp
namespace vs2::game::save {
void draw_choice_dialog();
void draw_choice_buttons(uint32_t mode);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1191E4, game::save::draw_choice_dialog> save_draw_choice_dialog{};
inline constexpr GameFunction<0x0C11B152, game::save::draw_choice_buttons> save_draw_choice_buttons{};
}  // namespace vs2::game::call

// clock.cpp
namespace vs2::game::save {
int32_t rtc_init();
void rtc_tick();
// A date and time as the game computes it from the clock.
struct ClockTime {
    int16_t year;
    uint8_t month, day, hour, minute, second;
    uint8_t weekday;
    uint8_t moonAge;   // days
    uint8_t unused;   // the record is ten bytes
};
uint32_t rtc_get_datetime(ClockTime& date);
void rtc_date_to_seconds(ClockTime& date, uint32_t& seconds_out);
void rtc_seconds_to_date(uint32_t seconds, ClockTime& date);
uint32_t rtc_read_stable(uint32_t fallback);
int32_t rtc_read_raw(uint32_t& seconds_out);
uint32_t rtc_weekday_formula(uint32_t year, uint32_t month, uint32_t day);
uint32_t rtc_moon_age_days(ClockTime& date);
void rtc_read_date_bcd(uint32_t output, uint32_t date_address);
// A date as the memory card keeps it: century, year, month, day, hour, minute, second and weekday in BCD.
struct CardDate {
    uint8_t bcd[8];
};
void rtc_decode_date(uint32_t output, CardDate& input);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0237A4, game::save::rtc_init> rtc_init{};
inline constexpr GameFunction<0x0C0237DC, game::save::rtc_tick> rtc_tick_isr{};
inline constexpr GameFunction<0x0C023806, game::save::rtc_get_datetime> rtc_get_datetime{};
inline constexpr GameFunction<0x0C0238FC, game::save::rtc_date_to_seconds> rtc_date_to_seconds{};
inline constexpr GameFunction<0x0C023990, game::save::rtc_seconds_to_date> rtc_seconds_to_date{};
inline constexpr GameFunction<0x0C023AD0, game::save::rtc_read_stable> rtc_read_stable{};
inline constexpr GameFunction<0x0C023BB4, game::save::rtc_read_raw> rtc_read_raw{};
inline constexpr GameFunction<0x0C023C08, game::save::rtc_weekday_formula> rtc_weekday_formula{};
inline constexpr GameFunction<0x0C023C44, game::save::rtc_moon_age_days> rtc_moon_age_days{};
inline constexpr GameFunction<0x0C03649C, game::save::rtc_read_date_bcd> rtc_read_date_bcd{};
inline constexpr GameFunction<0x0C036522, game::save::rtc_decode_date> rtc_decode_year{};
}  // namespace vs2::game::call

// daily_stats_reset.cpp
namespace vs2::game::save {
void reset_daily_stats();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A224, game::save::reset_daily_stats> engine_store_clock_record{};
}  // namespace vs2::game::call

// drive_can_start.cpp
namespace vs2::game::save {
int32_t drive_can_start(uint32_t drive);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033222, game::save::drive_can_start> save_io_port_can_start_check{};
}  // namespace vs2::game::call

// drive_retry.cpp
namespace vs2::game::save {
int32_t entry_get_media_info(uint32_t port, uint32_t info);
int32_t entry_read_blocks(uint32_t port, uint32_t first, uint32_t buffer);
int32_t entry_write_blocks(uint32_t port, uint32_t first, uint32_t buffer);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0324E8, game::save::entry_get_media_info> vmu_entry_get_media_info{};
inline constexpr GameFunction<0x0C0325B8, game::save::entry_read_blocks> vmu_entry_read_blocks{};
inline constexpr GameFunction<0x0C03268C, game::save::entry_write_blocks> vmu_entry_write_blocks{};
}  // namespace vs2::game::call

// drive_workers.cpp
namespace vs2::game::save {
int32_t read_blocks(uint32_t slot, uint32_t firstBlock, uint32_t buffer);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03EF06, game::save::read_blocks> io_port_read_blocks{};
}  // namespace vs2::game::call

// goal_list_row.cpp
namespace vs2::game::save {
void draw_goal_list_row(uint32_t index, uint32_t rowArg, uint32_t y, uint32_t highlight);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11956A, game::save::draw_goal_list_row> save_draw_goal_list_row{};
}  // namespace vs2::game::call

// goal_replay_overlay.cpp
namespace vs2::game::save {
void goal_replay_overlay(uint32_t caption, ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11BF60, game::save::goal_replay_overlay> save_setup_goal_replay_slot{};
}  // namespace vs2::game::call

// goal_replay_save.cpp
namespace vs2::game::save {
int32_t save_goal_replay_step(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C120454, game::save::save_goal_replay_step> save_goal_replay_step{};
}  // namespace vs2::game::call

// lcd.cpp
namespace vs2::game::save {
uint32_t slot_combined_byte(uint32_t slot);
int lcd_blit(uint32_t slot, uint32_t first, uint32_t second);
int is_lcd_device(uint32_t slot);
uint32_t lcd_blit_mode(uint32_t a, uint32_t b, uint32_t mode, uint32_t d);
uint32_t invoke_slot_hook(uint32_t index, uint32_t b, uint32_t c, uint32_t d);
uint32_t ready_port_mask();
uint32_t call_mode_handler(uint32_t index, uint32_t value);
uint32_t slot_record_76(uint32_t index);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023F50, game::save::slot_combined_byte> io_slot_combined_byte{};
inline constexpr GameFunction<0x0C023FBC, game::save::lcd_blit> vmu_lcd_blit{};
inline constexpr GameFunction<0x0C02406E, game::save::is_lcd_device> vmu_is_lcd_device{};
inline constexpr GameFunction<0x0C0240E4, game::save::lcd_blit_mode> vmu_lcd_blit_mode{};
inline constexpr GameFunction<0x0C032B7E, game::save::invoke_slot_hook> vmu_invoke_slot_hook{};
inline constexpr GameFunction<0x0C0331E8, game::save::ready_port_mask> io_ports_ready_mask{};
inline constexpr GameFunction<0x0C03627C, game::save::call_mode_handler> vmu_call_mode_handler{};
inline constexpr GameFunction<0x0C121F86, game::save::slot_record_76> vmu_get_slot_record{};
}  // namespace vs2::game::call

// port_block_copy.cpp
namespace vs2::game::save {
int32_t copy_port_block(uint32_t port);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C110D84, game::save::copy_port_block> match_store_stat_bytes{};
}  // namespace vs2::game::call

// replay_card_fields.cpp
namespace vs2::game::save {
uint32_t pack_replay_file();
void unpack_replay_file();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C118FD4, game::save::pack_replay_file> match_replay_pack_for_save{};
inline constexpr GameFunction<0x0C119024, game::save::unpack_replay_file> match_replay_unpack_for_load{};
}  // namespace vs2::game::call

// replay_card_layout.cpp
namespace vs2::game::save {
void replay_pack_for_save(uint32_t replay, uint32_t card);
void replay_unpack_from_save(uint32_t replay, uint32_t card);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C117894, game::save::replay_pack_for_save> replay_pack_for_save{};
inline constexpr GameFunction<0x0C118098, game::save::replay_unpack_from_save> replay_unpack_from_save{};
}  // namespace vs2::game::call

// replay_card_pack.cpp
namespace vs2::game::save {
uint32_t pack_card_file(uint32_t image, uint32_t file);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1187D8, game::save::pack_card_file> replay_pack_card_file{};
}  // namespace vs2::game::call

// replay_file_unpack.cpp
namespace vs2::game::save {
void unpack_card_file(uint32_t out, uint32_t file);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C118E16, game::save::unpack_card_file> replay_file_unpack{};
}  // namespace vs2::game::call

// rtc_finish.cpp
namespace vs2::game::save {
uint32_t rtc_finish();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0237CE, game::save::rtc_finish> rtc_clear_cached_seconds_and_tail_call{};
}  // namespace vs2::game::call

// rtc_read.cpp
namespace vs2::game::save {
uint32_t rtc_read_consensus();
void rtc_read_fields(uint32_t out);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023B48, game::save::rtc_read_consensus> rtc_read_consensus{};
inline constexpr GameFunction<0x0C1222CA, game::save::rtc_read_fields> rtc_read_fields{};
}  // namespace vs2::game::call

// save_block.cpp
namespace vs2::game::save {
uint32_t image_crc(uint32_t image);
void image_reset();
uint32_t bump_and_commit(uint32_t kind);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0768C0, game::save::image_crc> util_crc16_block{};
inline constexpr GameFunction<0x0C076ADC, game::save::image_reset> save_reset_block{};
inline constexpr GameFunction<0x0C076B9C, game::save::bump_and_commit> save_bump_and_commit{};
}  // namespace vs2::game::call

// save_entries.cpp
namespace vs2::game::save {
uint32_t save_init_slot_entry(uint32_t port);
void save_update_record(uint32_t port);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C110E3C, game::save::save_init_slot_entry> save_init_slot_entry{};
inline constexpr GameFunction<0x0C1117F2, game::save::save_update_record> save_update_record{};
}  // namespace vs2::game::call

// save_entry_scan.cpp
namespace vs2::game::save {
uint32_t vmu_checked_read_record(uint32_t slot, uint32_t record);
uint32_t vmu_checked_read_next_record(uint32_t slot, uint32_t record);
uint32_t record_has_signature(uint32_t record);
int32_t save_entry_scan(uint32_t slot, uint32_t base, uint32_t count, uint32_t out);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022BD8, game::save::vmu_checked_read_record> vmu_checked_read_record{};
inline constexpr GameFunction<0x0C022C06, game::save::vmu_checked_read_next_record> vmu_checked_read_next_record{};
inline constexpr GameFunction<0x0C121F96, game::save::record_has_signature> save_record_has_signature{};
inline constexpr GameFunction<0x0C121FCE, game::save::save_entry_scan> save_entry_scan{};
}  // namespace vs2::game::call

// save_entry_scan_step.cpp
namespace vs2::game::save {
int32_t save_entry_scan_step(uint32_t slotArgument);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11DB1C, game::save::save_entry_scan_step> save_entry_scan_step{};
}  // namespace vs2::game::call

// save_image_copies.cpp
namespace vs2::game::save {
void validate_image();
uint32_t recover_image();
uint32_t commit_image(uint8_t kind);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0768EE, game::save::validate_image> save_validate_block{};
inline constexpr GameFunction<0x0C076A24, game::save::recover_image> save_recover_block{};
inline constexpr GameFunction<0x0C076B42, game::save::commit_image> save_commit_block{};
}  // namespace vs2::game::call

// save_menu_screen.cpp
namespace vs2::game::save {
int32_t save_menu_screen_step(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C112670, game::save::save_menu_screen_step> save_menu_screen_step{};
}  // namespace vs2::game::call

// save_screen_assets.cpp
namespace vs2::game::save {
void save_release_assets_and_sprites();
void save_release_assets_and_panels();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1203B0, game::save::save_release_assets_and_sprites> save_release_assets_and_sprites{};
inline constexpr GameFunction<0x0C1203E4, game::save::save_release_assets_and_panels> save_release_assets_and_panels{};
}  // namespace vs2::game::call

// save_select_screen.cpp
namespace vs2::game::save {
void draw_select_sprites(uint32_t port);
uint32_t handle_select_input(uint32_t port, uint32_t cursor, ContextPointer context);
void draw_option_panel(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C110EE8, game::save::draw_select_sprites> save_draw_select_sprites{};
inline constexpr GameFunction<0x0C110FEE, game::save::handle_select_input> save_handle_select_input{};
inline constexpr GameFunction<0x0C11191C, game::save::draw_option_panel> save_draw_option_panel{};
}  // namespace vs2::game::call

// save_slot_entry_step.cpp
namespace vs2::game::save {
uint32_t slot_entry_step(uint32_t port, uint32_t cursor, uint32_t otherCursor, ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C111126, game::save::slot_entry_step> save_slot_entry_step{};
}  // namespace vs2::game::call

// save_slot_panel.cpp
namespace vs2::game::save {
void draw_slot_panel(uint32_t slot, uint32_t selectedRow, ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1112D8, game::save::draw_slot_panel> save_draw_slot_panel{};
}  // namespace vs2::game::call

// save_timer_digits.cpp
namespace vs2::game::save {
uint32_t draw_goal_list(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11D226, game::save::draw_goal_list> save_draw_timer_digits{};
}  // namespace vs2::game::call

// settings_record.cpp
namespace vs2::game::save {
void save_pack_settings_record();
void save_unpack_settings_record();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C112874, game::save::save_pack_settings_record> save_pack_settings_record{};
inline constexpr GameFunction<0x0C112CA6, game::save::save_unpack_settings_record> save_unpack_settings_record{};
}  // namespace vs2::game::call

// slot_checks.cpp
namespace vs2::game::save {
void set_slot_names(uint32_t index, uint32_t name_a, uint32_t name_b);
int check_slot_valid(uint32_t object);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032CAC, game::save::set_slot_names> vmu_set_slot_name{};
inline constexpr GameFunction<0x0C03659C, game::save::check_slot_valid> vmu_check_slot_valid{};
}  // namespace vs2::game::call

// sound_options.cpp
namespace vs2::game::save {
void play_sound_options_entry(int32_t index, uint32_t kind, uint32_t pad);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1124FE, game::save::play_sound_options_entry> save_sound_options_play_entry{};
}  // namespace vs2::game::call

// sound_options_screen.cpp
namespace vs2::game::save {
uint32_t sound_options_screen(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C111A92, game::save::sound_options_screen> save_menu_voice_step{};
}  // namespace vs2::game::call

// stats_block_commit.cpp
namespace vs2::game::save {
uint32_t commit_stats_block();
void count_team_game(uint32_t first, uint32_t second);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C076B0C, game::save::commit_stats_block> save_copy_block_crc_tail{};
inline constexpr GameFunction<0x0C076BB0, game::save::count_team_game> save_bump_counter_278{};
}  // namespace vs2::game::call

// vmsfs_callbacks.cpp
namespace vs2::game::save {
uint32_t vmsfs_exec_callback(uint32_t drive, uint32_t second, uint32_t third);
int32_t vmsfs_init_work_mode(uint32_t blocks);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032B58, game::save::vmsfs_exec_callback> vmsfs_c_execcallback{};
inline constexpr GameFunction<0x0C032EBC, game::save::vmsfs_init_work_mode> vmsfs_init_work_new{};
}  // namespace vs2::game::call

// vmu.cpp
namespace vs2::game::save {
int32_t init_slot(uint32_t index, uint32_t name, uint32_t third, uint32_t fourth, uint32_t header, uint32_t last);
uint32_t set_active_index(uint32_t index);
uint32_t slot_flag(uint32_t index);
void set_slot_operation(uint32_t index, uint32_t value);
void set_slot_params(uint32_t index, uint32_t first, uint32_t second, uint32_t third, uint32_t fourth, uint32_t fifth,
                     uint32_t sixth);
uint32_t copy_slot_header(uint32_t index, uint32_t source);
void set_mode_handlers(uint32_t mode);
int32_t find_free_entry(uint32_t drive);
uint32_t drive_request_b(uint32_t drive);
uint32_t entry_address(uint32_t drive, uint32_t index);
void mark_entry_dirty(uint32_t drive, int32_t index);
uint32_t claim_name_slot();
uint32_t clear_slot_table(uint32_t table);
int stub_returns_zero();
int block_compare(uint32_t a, uint32_t b);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023180, game::save::init_slot> vmu_init_slot{};
inline constexpr GameFunction<0x0C0324E0, game::save::set_active_index> vmu_set_retry_budget{};
inline constexpr GameFunction<0x0C032C38, game::save::slot_flag> vmu_get_slot_flag{};
inline constexpr GameFunction<0x0C032C48, game::save::set_slot_operation> vmu_set_slot_operation{};
inline constexpr GameFunction<0x0C032C58, game::save::set_slot_params> vmu_set_slot_params{};
inline constexpr GameFunction<0x0C032D38, game::save::copy_slot_header> vmu_copy_slot_header{};
inline constexpr GameFunction<0x0C032D98, game::save::set_mode_handlers> vmu_set_mode_handlers{};
inline constexpr GameFunction<0x0C035E98, game::save::find_free_entry> vmu_find_free_entry{};
inline constexpr GameFunction<0x0C035EC8, game::save::drive_request_b> vmu_drive_request_block_read{};
inline constexpr GameFunction<0x0C036324, game::save::entry_address> vmu_slot_addr{};
inline constexpr GameFunction<0x0C03633E, game::save::mark_entry_dirty> vmu_slot_mark_dirty{};
inline constexpr GameFunction<0x0C03636C, game::save::claim_name_slot> vmu_claim_name_slot{};
inline constexpr GameFunction<0x0C03639A, game::save::clear_slot_table> vmu_clear_slot_table{};
inline constexpr GameFunction<0x0C0363A2, game::save::stub_returns_zero> vmu_noop_zero{};
inline constexpr GameFunction<0x0C03F218, game::save::block_compare> vmsfs_memcmp{};
}  // namespace vs2::game::call

// vmu_block.cpp
namespace vs2::game::save {
int32_t build_block(uint32_t out, uint32_t descriptor_address);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02360C, game::save::build_block> vmu_build_block_crc{};
}  // namespace vs2::game::call

// vmu_card_info.cpp
namespace vs2::game::save {
int32_t vmu_slot_read_card_info(uint32_t drive, uint32_t out);
int32_t vmu_slot_check_find_entry(uint32_t drive, uint32_t name);
int32_t vmu_read_drive_blocks_dispatch(uint32_t drive);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0339FC, game::save::vmu_slot_read_card_info> vmu_slot_read_card_info{};
inline constexpr GameFunction<0x0C03475A, game::save::vmu_slot_check_find_entry> vmu_slot_check_find_entry{};
inline constexpr GameFunction<0x0C03629E, game::save::vmu_read_drive_blocks_dispatch> vmu_read_drive_blocks_dispatch{};
}  // namespace vs2::game::call

// vmu_card_maintenance.cpp
namespace vs2::game::save {
int32_t vmu_format_card(uint32_t drive, uint32_t label, uint32_t icon, uint32_t date_source, uint32_t writeEveryBlock);
int32_t vmu_find_spare_block(uint32_t drive, uint32_t value);
int32_t vmu_find_table_value_downward(uint32_t drive, uint32_t value, int32_t low, int32_t high);
int32_t vmu_defragment(uint32_t drive, uint32_t buffer);
int32_t vmu_rewrite_directory(uint32_t drive);
int32_t vmu_write_root_block(uint32_t drive);
int32_t vmu_find_spare_fat_run(uint32_t drive);
int32_t vmu_read_whole_card(uint32_t drive, uint32_t buffer);
int32_t vmu_write_whole_card(uint32_t drive, uint32_t buffer);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0335EE, game::save::vmu_format_card> vmu_slot_dir_scan_main{};
inline constexpr GameFunction<0x0C03391E, game::save::vmu_find_spare_block> vmu_slot_entry_wrap{};
inline constexpr GameFunction<0x0C0339A8, game::save::vmu_find_table_value_downward> vmu_slot_entry_setup{};
inline constexpr GameFunction<0x0C03589E, game::save::vmu_defragment> vmu_slot_next_entry_loop{};
inline constexpr GameFunction<0x0C035A8E, game::save::vmu_rewrite_directory> vmu_read_dir_blocks_full{};
inline constexpr GameFunction<0x0C035EE2, game::save::vmu_write_root_block> vmu_slot_write_blocks_by_index{};
inline constexpr GameFunction<0x0C035FE6, game::save::vmu_find_spare_fat_run> vmu_write_fat_blocks_checked{};
inline constexpr GameFunction<0x0C03663C, game::save::vmu_read_whole_card> vmu_entry_read_blocks_checked{};
inline constexpr GameFunction<0x0C0366CA, game::save::vmu_write_whole_card> vmu_entry_write_blocks_checked{};
}  // namespace vs2::game::call

// vmu_card_sync.cpp
namespace vs2::game::save {
int32_t vmu_card_sync_step(uint32_t callerArgument);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11E920, game::save::vmu_card_sync_step> vmu_card_sync_step{};
}  // namespace vs2::game::call

// vmu_count_present.cpp
namespace vs2::game::save {
int32_t count_present(uint32_t name, uint32_t blocks, uint32_t status);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11D830, game::save::count_present> vmu_count_present{};
}  // namespace vs2::game::call

// vmu_directory.cpp
namespace vs2::game::save {
int32_t vmu_read_dir_blocks(uint32_t drive);
// A file's directory entry, parsed.
struct ParsedEntry {
    uint32_t index;          // not written by the parser
    uint32_t type;
    uint16_t headerOffset;
    uint8_t copyProtect, unused;
    uint32_t firstBlock;
    char name[16];           // 12 characters and a terminator
    CardDate date;
    uint32_t blocks;
};
void copy_entry_fields(uint32_t entry, ParsedEntry& parsed);
int32_t find_entry_by_name(uint32_t drive, uint32_t name, ParsedEntry& parsed);
int32_t read_drive_blocks(uint32_t drive);
int32_t vmu_write_fat_blocks(uint32_t drive);
int32_t find_last_table_value(uint32_t drive, uint32_t value);
int32_t allocate_block(uint32_t drive);
int32_t check_first_block_conflict(uint32_t drive, uint32_t value);
uint32_t write_table_value(uint32_t drive, uint32_t index, uint32_t value);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C035A1E, game::save::vmu_read_dir_blocks> vmu_read_dir_blocks{};
inline constexpr GameFunction<0x0C035D5C, game::save::copy_entry_fields> vmu_parse_entry{};
inline constexpr GameFunction<0x0C035DE4, game::save::find_entry_by_name> vmu_find_entry_by_name{};
inline constexpr GameFunction<0x0C035F0C, game::save::read_drive_blocks> vmu_read_drive_blocks{};
inline constexpr GameFunction<0x0C035F66, game::save::vmu_write_fat_blocks> vmu_write_fat_blocks{};
inline constexpr GameFunction<0x0C036138, game::save::find_last_table_value> vmu_find_last_table_value{};
inline constexpr GameFunction<0x0C03618C, game::save::allocate_block> vmu_allocate_block{};
inline constexpr GameFunction<0x0C0361D2, game::save::check_first_block_conflict> vmu_check_first_block_conflict{};
inline constexpr GameFunction<0x0C036248, game::save::write_table_value> vmu_write_table_value{};
}  // namespace vs2::game::call

// vmu_directory_write.cpp
namespace vs2::game::save {
int32_t vmu_write_dir_entry(uint32_t handle_address, uint32_t restart_progress);
int32_t vmu_write_dir_blocks(uint32_t drive_index);
int32_t vmu_write_fat_with_retry(uint32_t drive_index);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C034184, game::save::vmu_write_dir_entry> vmu_write_dir_entry{};
inline constexpr GameFunction<0x0C035BB2, game::save::vmu_write_dir_blocks> vmu_write_dir_blocks{};
inline constexpr GameFunction<0x0C036082, game::save::vmu_write_fat_with_retry> vmu_write_fat_with_retry{};
}  // namespace vs2::game::call

// vmu_draw.cpp
namespace vs2::game::save {
void draw_block_meter(uint32_t blocks, uint32_t column, uint32_t row, int16_t needed);
int32_t draw_message_panel(uint32_t message, uint32_t slot);
void draw_slot_select(uint32_t mode, ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11AB6C, game::save::draw_block_meter> vmu_draw_block_meter{};
inline constexpr GameFunction<0x0C11B3D0, game::save::draw_message_panel> vmu_draw_panel{};
inline constexpr GameFunction<0x0C11C4F2, game::save::draw_slot_select> vmu_slot_select_update{};
}  // namespace vs2::game::call

// vmu_drive_state.cpp
namespace vs2::game::save {
void vmu_reset_hotplug_state_and_stop_tasks();
int32_t vmu_shutdown_if_all_slots_idle();
int32_t vmu_identify_card(uint32_t drive_index);
int32_t vmu_mount_alternate(uint32_t drive_index);
int32_t vmu_reset_drive_state(uint32_t drive_index);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02284C, game::save::vmu_reset_hotplug_state_and_stop_tasks> vmu_reset_hotplug_state_and_stop_tasks{};
inline constexpr GameFunction<0x0C02286A, game::save::vmu_shutdown_if_all_slots_idle> vmu_shutdown_if_all_slots_idle{};
inline constexpr GameFunction<0x0C033356, game::save::vmu_identify_card> vmu_slot_dispatch_read_blocks{};
inline constexpr GameFunction<0x0C033432, game::save::vmu_mount_alternate> vmu_invoke_slot_hook_tail{};
inline constexpr GameFunction<0x0C0334D0, game::save::vmu_reset_drive_state> vmu_slot_entry_flag_check{};
}  // namespace vs2::game::call

// vmu_fat_scans.cpp
namespace vs2::game::save {
int32_t vmu_first_used_block(uint32_t drive);
int32_t vmu_last_free_block(uint32_t drive, int32_t lowest);
uint32_t vmu_entry_by_first_block(uint32_t drive, uint32_t firstBlock);
int32_t vmu_check_table_links(uint32_t drive);
int32_t vmu_file_seek_blocks(uint32_t handleAddress, uint32_t count);
int32_t vmu_write_game_file_blocks(uint32_t drive, uint32_t name, uint32_t source, uint32_t first, uint32_t count);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03571A, game::save::vmu_first_used_block> vmu_clear_slot_flags_mask65535{};
inline constexpr GameFunction<0x0C03576A, game::save::vmu_last_free_block> vmu_clear_slot_flags_mask65532{};
inline constexpr GameFunction<0x0C0357BE, game::save::vmu_entry_by_first_block> vmu_clear_slot_flags{};
inline constexpr GameFunction<0x0C03582E, game::save::vmu_check_table_links> vmu_call_mode_handler_mask{};
inline constexpr GameFunction<0x0C036C1C, game::save::vmu_file_seek_blocks> vmu_call_mode_handler_clear_65530{};
inline constexpr GameFunction<0x0C036DAA, game::save::vmu_write_game_file_blocks> vmu_check_chain_write_entry{};
}  // namespace vs2::game::call

// vmu_file_create.cpp
namespace vs2::game::save {
int32_t vmu_create_file(uint32_t drive, uint32_t name, uint32_t date_source, uint32_t& handle_out);
int32_t vmu_write_file_verified(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks, uint32_t dateSource,
                                uint32_t handleByte);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033F7A, game::save::vmu_create_file> vmu_create_file{};
inline constexpr GameFunction<0x0C0368F0, game::save::vmu_write_file_verified> vmu_write_file_verified{};
}  // namespace vs2::game::call

// vmu_file_delete.cpp
namespace vs2::game::save {
int32_t vmu_delete_file(uint32_t drive, uint32_t name);
int32_t vmu_check_chain_links(uint32_t drive, uint32_t name);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C034CA6, game::save::vmu_delete_file> vmu_delete_file{};
inline constexpr GameFunction<0x0C0363A6, game::save::vmu_check_chain_links> vmu_check_chain_links{};
}  // namespace vs2::game::call

// vmu_file_entries.cpp
namespace vs2::game::save {
int32_t vmu_get_file_info_unless_busy(uint32_t drive, uint32_t name, uint32_t info);
int32_t vmu_get_file_info(uint32_t drive, uint32_t name, uint32_t info);
int32_t vmu_delete_file_checked(uint32_t drive, uint32_t name);
int32_t vmu_delete_file_range(uint32_t drive, uint32_t names, int32_t count);
int32_t vmu_rename_file(uint32_t drive, uint32_t old_name, uint32_t new_name);
int32_t vmu_set_file_attributes(uint32_t drive, uint32_t name, uint32_t header_offset, uint32_t copy_protect);
int32_t vmu_get_game_file_name(uint32_t drive, uint32_t name_out);
int32_t vmu_find_game_file_entry(uint32_t drive, ParsedEntry& parsed);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022FD2, game::save::vmu_get_file_info_unless_busy> vmu_get_file_info_by_name_unless_busy{};
inline constexpr GameFunction<0x0C0334FC, game::save::vmu_get_file_info> vmu_slot_validate_and_read{};
inline constexpr GameFunction<0x0C034D60, game::save::vmu_delete_file_checked> vmu_delete_file_checked{};
inline constexpr GameFunction<0x0C034E44, game::save::vmu_delete_file_range> vmu_delete_file_range{};
inline constexpr GameFunction<0x0C034F66, game::save::vmu_rename_file> vmu_find_entry_then_write{};
inline constexpr GameFunction<0x0C035298, game::save::vmu_set_file_attributes> vmu_find_entry_then_write_block{};
inline constexpr GameFunction<0x0C035458, game::save::vmu_get_game_file_name> vmu_slot_next_entry_checked{};
inline constexpr GameFunction<0x0C035E58, game::save::vmu_find_game_file_entry> vmu_parse_entry_fields{};
}  // namespace vs2::game::call

// vmu_file_head_read.cpp
namespace vs2::game::save {
int32_t read_file_head(uint32_t slot, uint32_t destination, uint32_t name);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C12213E, game::save::read_file_head> engine_vmu_block_crc_check{};
}  // namespace vs2::game::call

// vmu_file_header.cpp
namespace vs2::game::save {
int32_t vmu_build_file_header(uint32_t port, uint32_t data, uint32_t kind, uint32_t data_bytes, uint32_t file_text,
                              uint32_t name, uint32_t header, uint8_t icon_offset);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1221C0, game::save::vmu_build_file_header> vmu_build_file_header{};
}  // namespace vs2::game::call

// vmu_file_io.cpp
namespace vs2::game::save {
int32_t vmu_write_next_chain_block(uint32_t handle_address, uint32_t source);
int32_t vmu_read_next_chain_block(uint32_t handle_address, uint32_t destination);
int32_t vmu_read_file(uint32_t drive, uint32_t name, uint32_t destination, uint32_t blocks);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0343C6, game::save::vmu_write_next_chain_block> vmu_write_next_chain_block{};
inline constexpr GameFunction<0x0C03466A, game::save::vmu_read_next_chain_block> vmu_read_next_chain_block{};
inline constexpr GameFunction<0x0C03673A, game::save::vmu_read_file> vmu_read_file{};
}  // namespace vs2::game::call

// vmu_file_screen.cpp
namespace vs2::game::save {
int32_t vmu_file_screen_step(uint32_t operation, ContextPointer context);
uint32_t vmu_file_screen_entry_step(uint32_t mode);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11EEEC, game::save::vmu_file_screen_step> vmu_file_screen_step{};
inline constexpr GameFunction<0x0C1202AE, game::save::vmu_file_screen_entry_step> vmu_file_screen_entry_step{};
}  // namespace vs2::game::call

// vmu_files.cpp
namespace vs2::game::save {
uint32_t read_file_payload(uint32_t slot, uint32_t destination);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122104, game::save::read_file_payload> file_open_handle{};
}  // namespace vs2::game::call

// vmu_free_blocks.cpp
namespace vs2::game::save {
int32_t vmu_count_free_blocks(uint32_t drive, int32_t mode);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033B16, game::save::vmu_count_free_blocks> vmu_count_free_blocks{};
}  // namespace vs2::game::call

// vmu_game_file.cpp
namespace vs2::game::save {
int32_t vmu_create_game_file(uint32_t drive, uint32_t name, uint32_t date_source, uint32_t& handle_out);
int32_t vmu_write_file_blocks(uint32_t handle_address, uint32_t source, int32_t count);
int32_t vmu_write_next_game_block(uint32_t handle_address, uint32_t source);
int32_t vmu_read_file_blocks(uint32_t handle_address, uint32_t destination, int32_t count);
int32_t vmu_write_game_file_verified(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks, uint32_t dateSource,
                                     uint32_t handleByte);
int32_t vmu_read_file_part(uint32_t drive, uint32_t name, uint32_t destination, uint32_t first, uint32_t count);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033E12, game::save::vmu_create_game_file> vmu_slot_open_entry_checked{};
inline constexpr GameFunction<0x0C034300, game::save::vmu_write_file_blocks> vmu_write_dir_entry_chain{};
inline constexpr GameFunction<0x0C0344E6, game::save::vmu_write_next_game_block> vmu_write_next_chain_block_checked{};
inline constexpr GameFunction<0x0C0345F2, game::save::vmu_read_file_blocks> vmu_read_next_chain_block_wrap{};
inline constexpr GameFunction<0x0C036AFC, game::save::vmu_write_game_file_verified> vmu_read_file_verify_compare{};
inline constexpr GameFunction<0x0C036C82, game::save::vmu_read_file_part> vmu_slot_next_entry_open{};
}  // namespace vs2::game::call

// vmu_init.cpp
namespace vs2::game::save {
uint32_t init_handler_table(uint32_t argument, uint32_t slot_mask, uint32_t count);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032DC6, game::save::init_handler_table> vmu_init_handler_table{};
}  // namespace vs2::game::call

// vmu_lcd_frame.cpp
namespace vs2::game::save {
uint32_t lcd_show_frame(uint32_t image, uint32_t portArgument);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10CBFA, game::save::lcd_show_frame> vmu_lcd_show_frame{};
}  // namespace vs2::game::call

// vmu_mount.cpp
namespace vs2::game::save {
int32_t vmu_slot_dispatch(uint32_t drive_index);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033256, game::save::vmu_slot_dispatch> vmu_slot_dispatch{};
}  // namespace vs2::game::call

// vmu_operations.cpp
namespace vs2::game::save {
int32_t vmu_begin_operation_7(uint32_t slot, uint32_t name);
int32_t vmu_next_entry_unless_busy(uint32_t slot, uint32_t argument);
int32_t vmu_begin_operation_11(uint32_t slot, uint32_t name, uint32_t a, uint32_t b);
int32_t vmu_begin_operation_14(uint32_t slot, uint32_t name, uint32_t a, uint32_t b, uint32_t c);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022EB2, game::save::vmu_begin_operation_7> vmu_begin_operation_7_with_name{};
inline constexpr GameFunction<0x0C023094, game::save::vmu_next_entry_unless_busy> vmu_next_entry_unless_busy{};
inline constexpr GameFunction<0x0C023128, game::save::vmu_begin_operation_11> vmu_begin_operation_11{};
inline constexpr GameFunction<0x0C02323C, game::save::vmu_begin_operation_14> vmu_begin_operation_14_with_name{};
}  // namespace vs2::game::call

// vmu_saved_goals_screen.cpp
namespace vs2::game::save {
int32_t vmu_saved_goals_screen_step(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1218F0, game::save::vmu_saved_goals_screen_step> vmu_saved_goals_screen_step{};
}  // namespace vs2::game::call

// vmu_scan_status.cpp
namespace vs2::game::save {
uint32_t vmu_scan_slot_has_room();
void vmu_draw_scan_status(uint32_t out, uint32_t first, uint32_t second);
void vmu_draw_scan_pad(uint32_t out, uint32_t pad, uint32_t slot);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11CF16, game::save::vmu_scan_slot_has_room> vmu_scan_slot_records{};
inline constexpr GameFunction<0x0C11DBB6, game::save::vmu_draw_scan_status> vmu_draw_scan_status{};
inline constexpr GameFunction<0x0C11DCF0, game::save::vmu_draw_scan_pad> vmu_draw_scan_pad{};
}  // namespace vs2::game::call

// vmu_screen.cpp
namespace vs2::game::save {
int32_t vmu_screen_step(ContextPointer ctx);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11E2D6, game::save::vmu_screen_step> vmu_screen_step{};
}  // namespace vs2::game::call

// vmu_screen_entry.cpp
namespace vs2::game::save {
uint32_t vmu_screen_frame(uint32_t mode);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C120350, game::save::vmu_screen_frame> vmu_screen_frame{};
}  // namespace vs2::game::call

// vmu_screen_prompt.cpp
namespace vs2::game::save {
void vmu_screen_draw_prompt(uint32_t layout, uint32_t variant, ContextPointer context);
void vmu_screen_draw_list(ContextPointer context);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11AE5A, game::save::vmu_screen_draw_prompt> vmu_screen_draw_prompt{};
inline constexpr GameFunction<0x0C11CF4E, game::save::vmu_screen_draw_list> vmu_screen_draw_list{};
}  // namespace vs2::game::call

// vmu_screen_transition.cpp
namespace vs2::game::save {
int32_t vmu_screen_transition_step(uint32_t screen);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11DDEC, game::save::vmu_screen_transition_step> vmu_screen_transition_step{};
}  // namespace vs2::game::call

// vmu_slot_check.cpp
namespace vs2::game::save {
int32_t vmu_slot_open_entry(uint32_t slot, uint32_t name, uint32_t& handle);
int32_t vmu_slot_next_entry(uint32_t slot, uint32_t argument);
int32_t vmu_slot_check_ready(uint32_t slot);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C033CFC, game::save::vmu_slot_open_entry> vmu_slot_open_entry{};
inline constexpr GameFunction<0x0C0353B8, game::save::vmu_slot_next_entry> vmu_slot_next_entry{};
inline constexpr GameFunction<0x0C03551A, game::save::vmu_slot_check_ready> vmu_slot_check_ready{};
}  // namespace vs2::game::call

// vmu_slot_hooks.cpp
namespace vs2::game::save {
uint32_t slot_hook_set_all(uint32_t callback);
uint32_t slot_second_hook_set_all(uint32_t callback);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032BF0, game::save::slot_hook_set_all> vmu_slot_hook_set_all{};
inline constexpr GameFunction<0x0C032C08, game::save::slot_second_hook_set_all> vmu_slot_second_hook_set_all{};
}  // namespace vs2::game::call

// vmu_slot_marks.cpp
namespace vs2::game::save {
void mark_config_file_slots();
void mark_usable_slots(uint8_t fileType, uint32_t minimumBlocks);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11D996, game::save::mark_config_file_slots> vmu_mark_config_file_slots{};
inline constexpr GameFunction<0x0C11DA0E, game::save::mark_usable_slots> vmu_mark_usable_slots{};
}  // namespace vs2::game::call

// vmu_slots.cpp
namespace vs2::game::save {
void build_present_mask(uint8_t& mask);
void get_slot_status(uint32_t file, uint32_t slot, uint32_t out, uint32_t mayCreate, uint32_t blocksNeeded);
void update_present_bits();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C11C48E, game::save::build_present_mask> vmu_build_present_mask{};
inline constexpr GameFunction<0x0C11D764, game::save::get_slot_status> vmu_get_slot_status{};
inline constexpr GameFunction<0x0C11D912, game::save::update_present_bits> vmu_update_present_bits{};
}  // namespace vs2::game::call

// vmu_work_buffers.cpp
namespace vs2::game::save {
int32_t vmu_init_work_buffers(int32_t layout_blocks, uint32_t port_mask, uint32_t buffer);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032EF8, game::save::vmu_init_work_buffers> vmu_init_work_buffers{};
}  // namespace vs2::game::call

// vmu_work_clear.cpp
namespace vs2::game::save {
uint32_t clear_work_block();
uint32_t clear_work_tables();
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032898, game::save::clear_work_block> save_clear_1024_block{};
inline constexpr GameFunction<0x0C0331A8, game::save::clear_work_tables> save_init_work_tables_helper{};
}  // namespace vs2::game::call

// vmu_file_io.cpp
namespace vs2::game::save {
int32_t vmu_write_file(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks, uint32_t dateSource, uint32_t flags);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0367DE, game::save::vmu_write_file> vmu_write_file{};
}  // namespace vs2::game::call

// vmu_game_file.cpp
namespace vs2::game::save {
int32_t vmu_write_game_file(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks, uint32_t dateSource, uint32_t flags);
}  // namespace vs2::game::save
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0369E4, game::save::vmu_write_game_file> vmu_write_file_verified_dir{};
}  // namespace vs2::game::call
