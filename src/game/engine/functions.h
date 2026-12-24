// Functions of src/game/engine that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"
#include "gfx/sprite_info.h"
#include "player/action_word.h"

// anim_key_dispatch.cpp
namespace vs2::game::engine {
uint32_t dispatch_anim_kind(uint32_t first, uint32_t second, uint32_t owner, uint32_t fourth, uint8_t& kind);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0ED614, game::engine::dispatch_anim_kind> anim_key_dispatch{};
}  // namespace vs2::game::call

// asset.cpp
namespace vs2::game::engine {
void asset_load_table(uint32_t table_a, uint32_t table_b, uint32_t area_end);
uint32_t asset_area_start_for(uint32_t bytes);
uint32_t asset_free_entry(uint32_t entry_address);
void asset_chain_reset_scales(uint32_t head);
void asset_relocate_children(uint32_t entry_address, uint32_t offset);
void asset_init_index(uint32_t table, uint32_t bytes);
void asset_set_size_table(uint32_t table, uint32_t count);
void asset_set_remap_table(uint32_t table, uint32_t count);
int asset_lookup_index(uint32_t index);
void asset_requery_banks();
int asset_index_set(uint32_t index);
int asset_index_clear(uint32_t index);
int32_t asset_bind(uint32_t index, uint32_t descriptor, uint32_t offset, uint32_t argument);
int32_t asset_unbind(uint32_t index, uint32_t argument);
uint32_t asset_get_rect(uint32_t index);
void asset_fill_info(uint32_t source_address, SpriteInfo& output);
void asset_set_vector(SpriteInfo& info, float x, float y, float z);
void asset_set_info_fields(SpriteInfo& info, uint32_t angle, int32_t blendMode, uint32_t flags, float alpha);
void asset_init_info(SpriteInfo& info);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122F40, game::engine::asset_load_table> asset_load_table{};
inline constexpr GameFunction<0x0C122F5C, game::engine::asset_area_start_for> engine_asset_area_start_for{};
inline constexpr GameFunction<0x0C1238B2, game::engine::asset_free_entry> asset_free_entry{};
inline constexpr GameFunction<0x0C123B00, game::engine::asset_chain_reset_scales> asset_chain_reset_scales{};
inline constexpr GameFunction<0x0C123B22, game::engine::asset_relocate_children> engine_asset_relocate_children{};
inline constexpr GameFunction<0x0C123D30, game::engine::asset_init_index> asset_init_index{};
inline constexpr GameFunction<0x0C123D52, game::engine::asset_set_size_table> asset_set_entry_table{};
inline constexpr GameFunction<0x0C123D5C, game::engine::asset_set_remap_table> asset_set_record_table{};
inline constexpr GameFunction<0x0C123D88, game::engine::asset_lookup_index> asset_lookup_index{};
inline constexpr GameFunction<0x0C123DB8, game::engine::asset_requery_banks> engine_asset_requery_banks{};
inline constexpr GameFunction<0x0C123E12, game::engine::asset_index_set> asset_index_set{};
inline constexpr GameFunction<0x0C123E2C, game::engine::asset_index_clear> asset_index_clear{};
inline constexpr GameFunction<0x0C123E7A, game::engine::asset_bind> engine_asset_bind{};
inline constexpr GameFunction<0x0C123EFA, game::engine::asset_unbind> engine_asset_unbind{};
inline constexpr GameFunction<0x0C123F3C, game::engine::asset_get_rect> asset_get_rect{};
inline constexpr GameFunction<0x0C124044, game::engine::asset_fill_info> asset_fill_info{};
inline constexpr GameFunction<0x0C1240BE, game::engine::asset_set_vector> asset_info_set_vec3{};
inline constexpr GameFunction<0x0C1240CC, game::engine::asset_set_info_fields> asset_info_set_fields{};
inline constexpr GameFunction<0x0C1240D8, game::engine::asset_init_info> asset_init_info{};
}  // namespace vs2::game::call

// asset_blocks.cpp
namespace vs2::game::engine {
void release_asset_entries(uint32_t block_address);
uint32_t bind_asset_block(uint32_t block_address, uint32_t offset, uint32_t bank);
uint32_t relocate_asset_block(uint32_t block_address);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C123680, game::engine::release_asset_entries> asset_release_entries{};
inline constexpr GameFunction<0x0C1237C0, game::engine::bind_asset_block> asset_bind_block{};
inline constexpr GameFunction<0x0C123930, game::engine::relocate_asset_block> asset_relocate_block{};
}  // namespace vs2::game::call

// asset_groups.cpp
namespace vs2::game::engine {
uint32_t release_slot(uint32_t slot);
void release_group(uint32_t group);
int32_t load_group_entry(uint32_t group, uint32_t entry);
uint32_t release_group_entry(uint32_t group, uint32_t entry);
int32_t load_language_pack();
void load_game_assets();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EC2D2, game::engine::release_slot> asset_release_slot{};
inline constexpr GameFunction<0x0C0EC45C, game::engine::release_group> asset_group_release_all{};
inline constexpr GameFunction<0x0C0EC4C6, game::engine::load_group_entry> asset_group_load_entry{};
inline constexpr GameFunction<0x0C0EC5A4, game::engine::release_group_entry> asset_group_release_entry{};
inline constexpr GameFunction<0x0C0ED594, game::engine::load_language_pack> asset_load_lang_pack{};
inline constexpr GameFunction<0x0C10D424, game::engine::load_game_assets> game_load_assets{};
}  // namespace vs2::game::call

// asset_load.cpp
namespace vs2::game::engine {
uint32_t asset_load(int32_t id, uint32_t destination);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C122F6C, game::engine::asset_load> asset_load{};
}  // namespace vs2::game::call

// asset_relocate.cpp
namespace vs2::game::engine {
void relocate_asset_table(uint32_t base);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10D47E, game::engine::relocate_asset_table> relocate_asset_table{};
}  // namespace vs2::game::call

// asset_slots.cpp
namespace vs2::game::engine {
int32_t asset_slot_update(uint32_t group);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0EC33C, game::engine::asset_slot_update> asset_slot_update{};
}  // namespace vs2::game::call

// asset_wait.cpp
namespace vs2::game::engine {
int32_t wait_with_loading_anim(uint32_t handle, int32_t mode);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1230EC, game::engine::wait_with_loading_anim> asset_wait_with_loading_anim{};
}  // namespace vs2::game::call

// bcd_time.cpp
namespace vs2::game::engine {
uint32_t bcd_time_add_hours(uint32_t time, int32_t hours);
uint32_t bcd_time_scale(uint32_t time, int32_t factor);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093042, game::engine::bcd_time_add_hours> bcd_time_add_hours{};
inline constexpr GameFunction<0x0C093090, game::engine::bcd_time_scale> bcd_time_scale{};
}  // namespace vs2::game::call

// bitfield_record.cpp
namespace vs2::game::engine {
void set_action_word(uint32_t source, player::ActionWord& action, uint32_t table, uint32_t side, uint8_t index,
                     ContextPointer context);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C062BC0, game::engine::set_action_word> util_bitfield_record_set{};
}  // namespace vs2::game::call

// byte_order_helpers.cpp
namespace vs2::game::engine {
uint32_t bcd_byte_to_binary(uint32_t value);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02FE98, game::engine::bcd_byte_to_binary> engine_nibble_index_from_byte{};
}  // namespace vs2::game::call

// cache_blocks.cpp
namespace vs2::game::engine {
void invalidate_cache_blocks(uint32_t /*address*/, uint32_t /*blocks*/);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02264A, game::engine::invalidate_cache_blocks> mem_cache_invalidate{};
}  // namespace vs2::game::call

// cache_maintenance.cpp
namespace vs2::game::engine {
void sys_cache_invalidate_arrays(uint32_t which);
void cpu_invalidate_operand_cache();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0225B4, game::engine::sys_cache_invalidate_arrays> sys_cache_invalidate_arrays{};
inline constexpr GameFunction<0x0C051F08, game::engine::cpu_invalidate_operand_cache> cpu_invalidate_operand_cache{};
}  // namespace vs2::game::call

// cache_shutdown.cpp
namespace vs2::game::engine {
void cpu_disable_caches_uncached();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0499C6, game::engine::cpu_disable_caches_uncached> sdk_or_flags_jump{};
}  // namespace vs2::game::call

// callback_remove.cpp
namespace vs2::game::engine {
int32_t callback_remove(uint32_t handle);
uint32_t callback_remove_masked(uint32_t handle);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02209C, game::engine::callback_remove> util_cb_remove{};
inline constexpr GameFunction<0x0C022368, game::engine::callback_remove_masked> util_cb_remove_masked{};
}  // namespace vs2::game::call

// crc.cpp
namespace vs2::game::engine {
uint32_t crc16(int32_t count, uint32_t data);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C043B08, game::engine::crc16> util_crc16_table{};
}  // namespace vs2::game::call

// device_init.cpp
namespace vs2::game::engine {
void init_devices();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10DA58, game::engine::init_devices> game_init_devices{};
}  // namespace vs2::game::call

// directory.cpp
namespace vs2::game::engine {
uint32_t parse_directory_record(uint32_t raw_address, uint32_t entry_address);
uint32_t find_directory_entry(uint32_t name, uint32_t table, uint32_t exact);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03048C, game::engine::parse_directory_record> file_parse_dir_record{};
inline constexpr GameFunction<0x0C0305F2, game::engine::find_directory_entry> file_find_dir_entry{};
}  // namespace vs2::game::call

// disc_directory.cpp
namespace vs2::game::engine {
int32_t file_load_directory(uint32_t buffer, uint32_t sector, uint32_t table_address, int32_t size);
uint32_t file_path_table_lookup(uint32_t buffer, uint32_t sector, int32_t table_size, uint32_t path);
uint32_t file_path_table_lookup_from(uint32_t buffer, uint32_t sector, int32_t table_size, uint32_t path,
                                     uint32_t first);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030522, game::engine::file_load_directory> file_load_directory{};
inline constexpr GameFunction<0x0C030662, game::engine::file_path_table_lookup> file_path_table_lookup{};
inline constexpr GameFunction<0x0C030762, game::engine::file_path_table_lookup_from> file_path_table_load_entry{};
}  // namespace vs2::game::call

// display_block_init.cpp
namespace vs2::game::engine {
void hud_init_display_block(ContextPointer object);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C092F58, game::engine::hud_init_display_block> hud_init_display_block{};
}  // namespace vs2::game::call

// fatal_error.cpp
namespace vs2::game::engine {
void fatal_error(uint32_t code, uint32_t detail);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10D9EC, game::engine::fatal_error> fatal_error{};
}  // namespace vs2::game::call

// file_read_aligned.cpp
namespace vs2::game::engine {
int32_t read_start_aligned(uint32_t request, uint32_t sectors, uint32_t buffer);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0217E0, game::engine::read_start_aligned> file_read_start_aligned{};
}  // namespace vs2::game::call

// file_request.cpp
namespace vs2::game::engine {
int check_cd001_signature(uint32_t descriptor);
int set_context_word_30(uint32_t value);
uint32_t file_req_init(uint32_t request, uint32_t buffer, uint32_t second, int32_t byte_size);
uint32_t file_req_setup(uint32_t request, uint32_t buffer, uint32_t second, int32_t byte_size);
uint32_t file_node_init(uint32_t node, uint32_t value);
int file_get_buf(uint32_t request, uint32_t& out);
int file_get_status(uint32_t request);
int file_get_count(uint32_t request);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02013A, game::engine::check_cd001_signature> gd_check_cd001_sig{};
inline constexpr GameFunction<0x0C02015C, game::engine::set_context_word_30> engine_set_context_word_30{};
inline constexpr GameFunction<0x0C020BBE, game::engine::file_req_init> file_req_init{};
inline constexpr GameFunction<0x0C0214DE, game::engine::file_req_setup> file_req_setup{};
inline constexpr GameFunction<0x0C02152C, game::engine::file_node_init> engine_file_node_init{};
inline constexpr GameFunction<0x0C021588, game::engine::file_get_buf> file_get_buf{};
inline constexpr GameFunction<0x0C021B00, game::engine::file_get_status> file_get_status{};
inline constexpr GameFunction<0x0C021C5C, game::engine::file_get_count> file_get_count{};
}  // namespace vs2::game::call

// file_sync.cpp
namespace vs2::game::engine {
int32_t read_sectors(uint32_t second, uint32_t count, uint32_t size_argument);
int32_t read_synchronously(uint32_t request, uint32_t buffer, uint32_t size);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0203EC, game::engine::read_sectors> file_read_sectors{};
inline constexpr GameFunction<0x0C02167A, game::engine::read_synchronously> file_read_sync{};
}  // namespace vs2::game::call

// flash_call_3.cpp
namespace vs2::game::engine {
int32_t flash_erase(uint32_t offset);
uint32_t flash_call_3(uint32_t a, uint32_t b, uint32_t c);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F38C, game::engine::flash_erase> engine_vector_b8_mode3{};
}  // namespace vs2::game::call

// flash_config.cpp
namespace vs2::game::engine {
int32_t sync_flash_config(uint32_t mask, uint32_t work_buffer);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03737C, game::engine::sync_flash_config> sys_cfg_sync_flash_block5{};
}  // namespace vs2::game::call

// frame_callbacks.cpp
namespace vs2::game::engine {
void callback_run_list(uint32_t index);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C021FFA, game::engine::callback_run_list> util_cb_run_list{};
}  // namespace vs2::game::call

// g2_dma_tables_init.cpp
namespace vs2::game::engine {
uint32_t init_g2_dma_tables();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03CEA8, game::engine::init_g2_dma_tables> engine_init_hw_tables{};
}  // namespace vs2::game::call

// game_main_init.cpp
namespace vs2::game::engine {
void game_main_init(uint32_t, uint32_t, uint32_t errorArgument);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10D560, game::engine::game_main_init> game_main_init{};
}  // namespace vs2::game::call

// gd_server.cpp
namespace vs2::game::engine {
uint32_t gdfs_server_poll();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020D1E, game::engine::gdfs_server_poll> gdfs_server_poll{};
}  // namespace vs2::game::call

// gd_subcode_q.cpp
namespace vs2::game::engine {
uint32_t subcode_crc16_update(uint32_t crc, uint32_t data, int32_t count);
int32_t subcode_q_crc_check(uint32_t record, uint32_t check);
uint32_t bcd_msf_to_frames(uint32_t msf);
int32_t decode_subcode_q(uint32_t block, uint32_t position);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02FE30, game::engine::subcode_crc16_update> engine_crc16_update_bytes{};
inline constexpr GameFunction<0x0C02FE6A, game::engine::subcode_q_crc_check> engine_crc16_verify_block{};
inline constexpr GameFunction<0x0C02FEB2, game::engine::bcd_msf_to_frames> engine_index_from_three_bytes{};
inline constexpr GameFunction<0x0C02FEEC, game::engine::decode_subcode_q> engine_decode_record_with_header{};
}  // namespace vs2::game::call

// global_words.cpp
namespace vs2::game::engine {
uint32_t get_word_0c1aa84c();
uint32_t get_word_0c362304();
uint32_t get_word_0c362308();
uint32_t get_word_0c1aa854();
void set_word_0c1aa854(uint32_t value);
void set_word_0c1aa850(uint32_t value);
void set_word_0c3624e0(uint32_t value);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1224DE, game::engine::get_word_0c1aa84c> gd_get_error_code{};
inline constexpr GameFunction<0x0C122514, game::engine::get_word_0c362304> gd_status_first_word_get{};
inline constexpr GameFunction<0x0C12251A, game::engine::get_word_0c362308> gd_status_second_word_get{};
inline constexpr GameFunction<0x0C1230DA, game::engine::get_word_0c1aa854> asset_wait_mode_get{};
inline constexpr GameFunction<0x0C1230E0, game::engine::set_word_0c1aa854> asset_wait_mode_set{};
inline constexpr GameFunction<0x0C1230E6, game::engine::set_word_0c1aa850> asset_loading_anim_sprite_set{};
inline constexpr GameFunction<0x0C125202, game::engine::set_word_0c3624e0> snd_set_ring_base{};
}  // namespace vs2::game::call

// handler_page_move.cpp
namespace vs2::game::engine {
void move_handler_page(uint32_t page);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05216C, game::engine::move_handler_page> engine_icache_irq_guard_enter{};
}  // namespace vs2::game::call

// interrupt_init.cpp
namespace vs2::game::engine {
void interrupt_registers_init();
void vector_table_init();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0499F0, game::engine::interrupt_registers_init> sys_interrupt_regs_init{};
inline constexpr GameFunction<0x0C049B20, game::engine::vector_table_init> engine_vector_table_init{};
}  // namespace vs2::game::call

// interrupts.cpp
namespace vs2::game::engine {
void cb_table_init_masked();
uint32_t irq_vector_swap(uint32_t code, uint32_t handler);
void timer_start_ch0();
void sys_table_entry_set_masked(uint32_t owner, uint32_t index, uint32_t first, uint32_t second);
void sys_icache_invalidate(uint32_t address, uint32_t argument);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02249A, game::engine::cb_table_init_masked> cb_table_init_masked{};
inline constexpr GameFunction<0x0C022730, game::engine::irq_vector_swap> irq_vector_swap{};
inline constexpr GameFunction<0x0C026730, game::engine::timer_start_ch0> timer_start_ch0{};
inline constexpr GameFunction<0x0C049C82, game::engine::sys_table_entry_set_masked> sys_table_entry_set_masked{};
inline constexpr GameFunction<0x0C0520FC, game::engine::sys_icache_invalidate> sys_icache_invalidate{};
}  // namespace vs2::game::call

// io_block_scan.cpp
namespace vs2::game::engine {
int32_t scan_block_table(uint32_t slot_address);
int32_t flash_manager_open(int32_t partition, uint32_t buffer);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F544, game::engine::scan_block_table> io_block_scan_table{};
inline constexpr GameFunction<0x0C03F864, game::engine::flash_manager_open> flash_manager_open{};
}  // namespace vs2::game::call

// io_blocks.cpp
namespace vs2::game::engine {
uint32_t strings_equal_limited(uint32_t first, uint32_t second);
int32_t check_block_crc(uint32_t request);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C035D12, game::engine::strings_equal_limited> str_equal_len{};
inline constexpr GameFunction<0x0C03F7AC, game::engine::check_block_crc> io_block_check_crc16{};
}  // namespace vs2::game::call

// io_port.cpp
namespace vs2::game::engine {
uint32_t read_port_d_masked();
void clear_write_hook();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03ED0E, game::engine::read_port_d_masked> engine_read_port_d_masked{};
inline constexpr GameFunction<0x0C03ED20, game::engine::clear_write_hook> io_clear_write_hook{};
}  // namespace vs2::game::call

// irq_setup.cpp
namespace vs2::game::engine {
void irq_vsync_init();
uint32_t irq_enable_source(int16_t event, uint32_t handler, uint32_t priority, uint32_t argument);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022278, game::engine::irq_vsync_init> irq_vsync_init{};
inline constexpr GameFunction<0x0C0222D0, game::engine::irq_enable_source> irq_enable_source{};
}  // namespace vs2::game::call

// jump_thunks.cpp
namespace vs2::game::engine {
uint32_t gd_fs_init(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node);
uint32_t gd_change_directory(uint32_t path);
uint32_t slot_hook_set_all(uint32_t callback);
uint32_t slot_second_hook_set_all(uint32_t callback);
int32_t slot_responds(uint32_t slot);
int32_t slot_check_ready(uint32_t slot);
int32_t vibration_unit_present(uint32_t unit);
uint32_t pvr_set_reg_0x74_sign(uint32_t value);
uint32_t device_entry_word32_equals(uint32_t index, uint32_t value);
uint32_t device_entry_byte12(uint32_t index);
uint32_t device_entry_check(uint32_t index);
void global_task_manager_tick();
uint32_t yield();
void clear_all_sprite_layer_flags();
uint32_t jump_to_0c021d74(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
uint32_t jump_to_pvr_set_reg_0x74_sign(uint32_t value);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020786, game::engine::gd_fs_init> gd_fs_init_thunk{};
inline constexpr GameFunction<0x0C021538, game::engine::gd_change_directory> gd_dev_call_20_arg2_zero_thunk{};
inline constexpr GameFunction<0x0C0229FA, game::engine::slot_hook_set_all> vmu_slot_hook_set_all_thunk{};
inline constexpr GameFunction<0x0C022A00, game::engine::slot_second_hook_set_all> vmu_slot_second_hook_set_all_thunk{};
inline constexpr GameFunction<0x0C022A12, game::engine::slot_responds> vmu_slot_responds_thunk{};
inline constexpr GameFunction<0x0C022ABC, game::engine::slot_check_ready> vmu_slot_check_ready_thunk{};
inline constexpr GameFunction<0x0C024120, game::engine::vibration_unit_present> vibration_unit_present_stub{};
inline constexpr GameFunction<0x0C02BD70, game::engine::pvr_set_reg_0x74_sign> pvr_set_reg_0x74_sign_thunk{};
inline constexpr GameFunction<0x0C03111E, game::engine::device_entry_word32_equals> maple_device_entry_word32_equals_thunk{};
inline constexpr GameFunction<0x0C0313CE, game::engine::device_entry_byte12> maple_device_entry_byte12_get_thunk{};
inline constexpr GameFunction<0x0C0313D4, game::engine::device_entry_check> maple_device_entry_check_thunk{};
inline constexpr GameFunction<0x0C0328AA, game::engine::global_task_manager_tick> task_global_manager_tick_thunk{};
inline constexpr GameFunction<0x0C03F322, game::engine::yield> task_yield_thunk{};
inline constexpr GameFunction<0x0C0E9070, game::engine::clear_all_sprite_layer_flags> sprite_layer_clear_flags_all_thunk{};
}  // namespace vs2::game::call

// linked_list.cpp
namespace vs2::game::engine {
void list_insert_front(uint32_t head_word, uint32_t tail_word, uint32_t node_address);
void list_insert_after(uint32_t head_word, uint32_t anchor_address, uint32_t node_address);
void list_remove(uint32_t head_word, uint32_t tail_word, uint32_t node_address);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0565B2, game::engine::list_insert_front> util_list_insert_front{};
inline constexpr GameFunction<0x0C0565D6, game::engine::list_insert_after> util_list_insert_after{};
inline constexpr GameFunction<0x0C0565F2, game::engine::list_remove> util_list_remove_node{};
}  // namespace vs2::game::call

// memory_copy.cpp
namespace vs2::game::engine {
uint32_t memcpy(uint32_t destination, uint32_t source, uint32_t size);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03CDA8, game::engine::memcpy> memcpy{};
}  // namespace vs2::game::call

// memory_utils.cpp
namespace vs2::game::engine {
int bytes_equal(uint32_t a, uint32_t b, int32_t count);
void fill_ff_bytes(uint32_t address, int32_t count);
int count_leading_zero_bits(uint32_t address, int32_t count);
void copy_words(uint32_t destination, uint32_t source, uint32_t bytes);
void copy_three_halfwords(uint32_t destination, uint32_t source);
void fill_384_words(uint32_t destination, uint32_t flag);
uint32_t fill_words_then_bytes(uint32_t destination, uint32_t value, uint32_t byte_count);
uint32_t copy_words_then_low_bytes(uint32_t destination, uint32_t source, uint32_t byte_count);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F404, game::engine::bytes_equal> util_compare_bytes_thunk{};
inline constexpr GameFunction<0x0C03F454, game::engine::fill_ff_bytes> util_fill_ff_bytes{};
inline constexpr GameFunction<0x0C03F468, game::engine::count_leading_zero_bits> util_count_leading_zero_bits{};
inline constexpr GameFunction<0x0C052618, game::engine::copy_words> util_copy_words_aligned{};
inline constexpr GameFunction<0x0C09C752, game::engine::copy_three_halfwords> util_copy_short3{};
inline constexpr GameFunction<0x0C10CA66, game::engine::fill_384_words> util_fill_words_384{};
inline constexpr GameFunction<0x0C10CD8E, game::engine::fill_words_then_bytes> mem_fill_u32{};
inline constexpr GameFunction<0x0C10CDD0, game::engine::copy_words_then_low_bytes> mem_copy_words_then_low_bytes{};
}  // namespace vs2::game::call

// model_node_relocate.cpp
namespace vs2::game::engine {
void model_node_relocate(uint32_t node, uint32_t base);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C123A50, game::engine::model_node_relocate> engine_recalc_scale_0_1{};
}  // namespace vs2::game::call

// name_compare.cpp
namespace vs2::game::engine {
int32_t names_equal_ignore_case(uint32_t a, uint32_t b, int32_t count);
uint32_t span_without(uint32_t text, uint32_t separators);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030398, game::engine::names_equal_ignore_case> str_equal_ignore_case_counted{};
inline constexpr GameFunction<0x0C030440, game::engine::span_without> str_equal_bytes_tail{};
}  // namespace vs2::game::call

// noop_hooks.cpp
namespace vs2::game::engine {
void empty_function();
void empty_function();
void empty_function();
void do_nothing();
int return_one();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
void do_nothing();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C041150, game::engine::empty_function> util_noop{};
inline constexpr GameFunction<0x0C04C0FA, game::engine::empty_function> util_noop_hook{};
inline constexpr GameFunction<0x0C052038, game::engine::empty_function> sys_noop_hook{};
inline constexpr GameFunction<0x0C058AC0, game::engine::do_nothing> util_noop_3{};
inline constexpr GameFunction<0x0C05AB60, game::engine::return_one> util_return_one{};
inline constexpr GameFunction<0x0C076558, game::engine::do_nothing> game_main_loop_early_hook_noop{};
inline constexpr GameFunction<0x0C0765C6, game::engine::do_nothing> game_main_loop_late_hook_noop{};
inline constexpr GameFunction<0x0C0767F6, game::engine::do_nothing> snd_noop_return{};
inline constexpr GameFunction<0x0C07F8E4, game::engine::do_nothing> match_init_hook_noop{};
inline constexpr GameFunction<0x0C07F8E8, game::engine::do_nothing> match_state_dispatch_hook_noop{};
inline constexpr GameFunction<0x0C08CE3A, game::engine::do_nothing> hud_main_draw_hook_noop{};
inline constexpr GameFunction<0x0C09A954, game::engine::do_nothing> util_return_stub{};
inline constexpr GameFunction<0x0C0A83FA, game::engine::do_nothing> match_step_dispatch_hook_noop{};
inline constexpr GameFunction<0x0C116B84, game::engine::do_nothing> match_event_track_hook_noop{};
inline constexpr GameFunction<0x0C116B94, game::engine::do_nothing> match_scene_setup_players_hook_a_noop{};
inline constexpr GameFunction<0x0C116B9C, game::engine::do_nothing> goal_net_update_hook_a_noop{};
inline constexpr GameFunction<0x0C116BA4, game::engine::do_nothing> effect_record_reset_before_hook_noop{};
inline constexpr GameFunction<0x0C116BA8, game::engine::do_nothing> effect_record_reset_after_hook_noop{};
inline constexpr GameFunction<0x0C116BB0, game::engine::do_nothing> match_scene_step_hook_noop{};
inline constexpr GameFunction<0x0C116BB4, game::engine::do_nothing> mode_reset_to_phase_0_hook_a_noop{};
inline constexpr GameFunction<0x0C116BB8, game::engine::do_nothing> match_setup_hook_noop{};
inline constexpr GameFunction<0x0C116BBC, game::engine::do_nothing> mode_reset_to_phase_0_hook_b_noop{};
inline constexpr GameFunction<0x0C116BC0, game::engine::do_nothing> match_slot_role_hook_noop{};
inline constexpr GameFunction<0x0C116BCC, game::engine::do_nothing> mode_entry_state_before_hook_noop{};
inline constexpr GameFunction<0x0C116BD4, game::engine::do_nothing> match_scene_setup_players_hook_b_noop{};
inline constexpr GameFunction<0x0C116BE4, game::engine::do_nothing> hud_panel_slots_hook_noop{};
inline constexpr GameFunction<0x0C116BF0, game::engine::do_nothing> hud_panel_slot_hook_noop{};
inline constexpr GameFunction<0x0C116C28, game::engine::do_nothing> hud_team_score_digits_hook_noop{};
inline constexpr GameFunction<0x0C116C30, game::engine::do_nothing> pk_shootout_result_hook_noop{};
inline constexpr GameFunction<0x0C116C40, game::engine::do_nothing> match_countdown_tick_hook_noop{};
inline constexpr GameFunction<0x0C116C44, game::engine::do_nothing> scene_fade_hook_noop{};
inline constexpr GameFunction<0x0C116C5C, game::engine::do_nothing> goal_net_update_hook_b_noop{};
}  // namespace vs2::game::call

// object_reset.cpp
namespace vs2::game::engine {
void clear_slot_table(uint32_t record);
void clear_slot_table_jump(uint32_t record);
void reset_slot(uint32_t record);
void reset_slot_tail(uint32_t record);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0AD6B0, game::engine::clear_slot_table> util_clear_slot_table{};
inline constexpr GameFunction<0x0C0AD7DA, game::engine::clear_slot_table_jump> util_clear_slot_table_jump{};
inline constexpr GameFunction<0x0C0EF126, game::engine::reset_slot> slot_reset_state{};
inline constexpr GameFunction<0x0C0EF1D6, game::engine::reset_slot_tail> slot_reset_ids{};
}  // namespace vs2::game::call

// object_tables.cpp
namespace vs2::game::engine {
void init_slot_position(uint32_t slot);
void build_object_pointer_table(ContextPointer object);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F38E, game::engine::init_slot_position> rand_init_slot_pos{};
inline constexpr GameFunction<0x0C0A4984, game::engine::build_object_pointer_table> util_build_object_table{};
}  // namespace vs2::game::call

// peripheral_hotplug.cpp
namespace vs2::game::engine {
uint32_t sys_peripheral_system_start(uint32_t a, uint32_t b, uint32_t slotOperation, uint32_t readyCallback);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C022788, game::engine::sys_peripheral_system_start> sys_peripheral_system_start{};
}  // namespace vs2::game::call

// player_tables_reset.cpp
namespace vs2::game::engine {
void team_reset_player_tables(ContextPointer object);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E137A, game::engine::team_reset_player_tables> team_reset_player_tables{};
}  // namespace vs2::game::call

// random_generator.cpp
namespace vs2::game::engine {
void random_reseed(ContextPointer object);
uint32_t random_next_state(ContextPointer object);
float random_float_abs(ContextPointer object);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A91C, game::engine::random_reseed> rand_reseed_object{};
inline constexpr GameFunction<0x0C10A9AA, game::engine::random_next_state> rand_next16{};
inline constexpr GameFunction<0x0C10AA1C, game::engine::random_float_abs> rand_float_abs{};
}  // namespace vs2::game::call

// random_tables.cpp
namespace vs2::game::engine {
void init_ai_slots();
void init_effect_entry(uint32_t entry_address);
void init_effect_table();
void reinit_effect_entries();
void init_effect_table_thunk();
void reset_layers();
void reseed_random(ContextPointer object, uint32_t seed);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08EFD0, game::engine::init_ai_slots> util_init_ai_slots{};
inline constexpr GameFunction<0x0C090DDC, game::engine::init_effect_entry> effect_entry_randomise{};
inline constexpr GameFunction<0x0C090EF0, game::engine::init_effect_table> rand_init_pos_table{};
inline constexpr GameFunction<0x0C090F50, game::engine::reinit_effect_entries> effect_table_refresh{};
inline constexpr GameFunction<0x0C090F8C, game::engine::init_effect_table_thunk> rand_init_pos_table_thunk{};
inline constexpr GameFunction<0x0C0EC0FC, game::engine::reset_layers> util_init_six_slots{};
inline constexpr GameFunction<0x0C10A964, game::engine::reseed_random> rand_seed_mul{};
}  // namespace vs2::game::call

// rank_tables.cpp
namespace vs2::game::engine {
void compare_orderings(uint32_t result);
void update_daily_ranking();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A16C, game::engine::compare_orderings> compare_orderings{};
inline constexpr GameFunction<0x0C10A2D2, game::engine::update_daily_ranking> stats_update_daily_ranking{};
}  // namespace vs2::game::call

// record_helpers.cpp
namespace vs2::game::engine {
void set_pair_40_degrees(uint32_t record);
void set_pair_15_degrees(uint32_t record);
float curve_smoothstep(uint32_t curve_address, uint32_t now);
uint32_t widen_to_table(uint32_t source, uint32_t offset, uint32_t bytes);
uint32_t narrow_from_table(uint32_t destination, uint32_t offset, uint32_t bytes);
void state_store_value(ContextPointer object, uint32_t state_address, uint32_t value);
void state_store_mode_value(ContextPointer object, uint32_t state);
int32_t lookup_checked_byte(int32_t index);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0F0AAC, game::engine::set_pair_40_degrees> util_set_fixed_pair_40_degrees{};
inline constexpr GameFunction<0x0C0F0ABA, game::engine::set_pair_15_degrees> util_set_fixed_pair_15_degrees{};
inline constexpr GameFunction<0x0C0F9230, game::engine::curve_smoothstep> curve_smoothstep_eval{};
inline constexpr GameFunction<0x0C0F92A4, game::engine::widen_to_table> util_copy_words_shift16{};
inline constexpr GameFunction<0x0C0F92C0, game::engine::narrow_from_table> util_copy_words_shr16{};
inline constexpr GameFunction<0x0C0F9532, game::engine::state_store_value> util_store_byte_if_changed{};
inline constexpr GameFunction<0x0C0F9554, game::engine::state_store_mode_value> engine_state_store_mode_value{};
inline constexpr GameFunction<0x0C0FD11C, game::engine::lookup_checked_byte> util_lookup_byte_0c{};
}  // namespace vs2::game::call

// record_setters.cpp
namespace vs2::game::engine {
void set_words_8_12(uint32_t record, uint32_t a, uint32_t b);
void clear_state_record(uint32_t record_address);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C09C768, game::engine::set_words_8_12> util_set_xy{};
inline constexpr GameFunction<0x0C0BC418, game::engine::clear_state_record> util_clear_struct{};
}  // namespace vs2::game::call

// replay_blocks.cpp
namespace vs2::game::engine {
void replay_block_regroup(uint32_t block);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C117668, game::engine::replay_block_regroup> replay_block_regroup{};
}  // namespace vs2::game::call

// replay_init.cpp
namespace vs2::game::engine {
void replay_init_buffers();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CDA28, game::engine::replay_init_buffers> replay_init_buffers{};
}  // namespace vs2::game::call

// screen_fade.cpp
namespace vs2::game::engine {
void screen_fade_reset();
void screen_fade_start(ContextPointer object, uint32_t flags, int32_t frames);
void screen_fade_step(ContextPointer object);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C08F618, game::engine::screen_fade_reset> screen_fade_reset{};
inline constexpr GameFunction<0x0C08F6A6, game::engine::screen_fade_start> screen_fade_start{};
inline constexpr GameFunction<0x0C09005A, game::engine::screen_fade_step> screen_fade_step{};
}  // namespace vs2::game::call

// sdk_heap.cpp
namespace vs2::game::engine {
uint32_t heap_init(uint32_t base, uint32_t size);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C049594, game::engine::heap_init> sdk_heap_init{};
}  // namespace vs2::game::call

// sdk_heap_free.cpp
namespace vs2::game::engine {
uint32_t heap_free(uint32_t data);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0496F4, game::engine::heap_free> free{};
}  // namespace vs2::game::call

// shutdown.cpp
namespace vs2::game::engine {
void shutdown_hook();
void shutdown_hook();
void shutdown_hardware();
void wait_cards_idle_and_shut_down();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0495CA, game::engine::shutdown_hook> engine_empty_hook_frame{};
inline constexpr GameFunction<0x0C05203C, game::engine::shutdown_hook> engine_hw_finish_hook_empty{};
inline constexpr GameFunction<0x0C10D948, game::engine::shutdown_hardware> engine_close_gd_file_chain{};
inline constexpr GameFunction<0x0C121F72, game::engine::wait_cards_idle_and_shut_down> engine_gd_sys_call_thunk{};
}  // namespace vs2::game::call

// slot_reset.cpp
namespace vs2::game::engine {
void util_reset_slots(uint32_t slots);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0CBF40, game::engine::util_reset_slots> util_reset_slots{};
}  // namespace vs2::game::call

// startup_tables.cpp
namespace vs2::game::engine {
void init_asset_sprite_tables();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10D370, game::engine::init_asset_sprite_tables> game_init_asset_sprite_tables{};
}  // namespace vs2::game::call

// string_compare.cpp
namespace vs2::game::engine {
int32_t strcmp(uint32_t first, uint32_t second);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03CD00, game::engine::strcmp> strcmp{};
}  // namespace vs2::game::call

// string_copy.cpp
namespace vs2::game::engine {
uint32_t strcpy(uint32_t destination, uint32_t source);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02FCDC, game::engine::strcpy> vmu_header_copy_str{};
}  // namespace vs2::game::call

// string_utils.cpp
namespace vs2::game::engine {
uint32_t name_hash(uint32_t text);
int string_length(uint32_t string);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030466, game::engine::name_hash> file_name_hash{};
inline constexpr GameFunction<0x0C035CF8, game::engine::string_length> str_length{};
}  // namespace vs2::game::call

// stub_calls.cpp
namespace vs2::game::engine {
uint32_t gd_call_5(uint32_t a, uint32_t b);
uint32_t call_wide_core_mode_1(uint32_t a, uint32_t b, uint32_t c);
void empty_return();
uint32_t bios_vector_e0_call();
int32_t vmu_begin_operation_7_thunk(uint32_t slot, uint32_t name);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02FD54, game::engine::gd_call_5> engine_bios_vector_jump_5{};
inline constexpr GameFunction<0x0C03CE80, game::engine::call_wide_core_mode_1> engine_clear_block_helper{};
inline constexpr GameFunction<0x0C03ED28, game::engine::empty_return> engine_empty_return{};
inline constexpr GameFunction<0x0C049570, game::engine::bios_vector_e0_call> engine_jump_via_8c0000e0{};
inline constexpr GameFunction<0x0C1222BC, game::engine::vmu_begin_operation_7_thunk> engine_gd_sys_call_thunk_22eb2{};
}  // namespace vs2::game::call

// sys_info_ready.cpp
namespace vs2::game::engine {
uint32_t sys_info_block_if_ready();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023ECC, game::engine::sys_info_block_if_ready> sys_cfg_get_block_info_if_ready{};
}  // namespace vs2::game::call

// system.cpp
namespace vs2::game::engine {
void callback_table_init();
uint32_t irq_find_slot(int16_t event);
uint32_t callback_add(uint32_t list, uint32_t function, uint32_t priority, uint32_t argument);
void irq_store_vbr_table_base();
void cache_purge(uint32_t, uint32_t);
int block_count(uint32_t a, uint32_t b, uint32_t extra);
void mem_pool_init(uint32_t size_a, uint32_t size_b);
void mem_pool_reset();
void copy_five_words();
uint32_t read_timer_counter();
uint32_t random_next();
void random_seed(uint32_t seed);
uint32_t function_table_address();
uint32_t to_upper_char(uint32_t ch);
void copy_bytes(uint32_t source, uint32_t destination, int32_t count);
void store_word_by_index(uint32_t index, uint32_t value);
uint32_t read_timer_counter();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C021FD0, game::engine::callback_table_init> util_cb_table_init{};
inline constexpr GameFunction<0x0C02201A, game::engine::irq_find_slot> irq_find_slot{};
inline constexpr GameFunction<0x0C02203A, game::engine::callback_add> util_cb_add{};
inline constexpr GameFunction<0x0C0223C8, game::engine::irq_store_vbr_table_base> irq_store_vbr_table_base{};
inline constexpr GameFunction<0x0C022670, game::engine::cache_purge> mem_cache_purge{};
inline constexpr GameFunction<0x0C0235B8, game::engine::block_count> util_block_count{};
inline constexpr GameFunction<0x0C024E80, game::engine::mem_pool_init> mem_pool_init{};
inline constexpr GameFunction<0x0C024EC0, game::engine::mem_pool_reset> mem_pool_reset{};
inline constexpr GameFunction<0x0C026090, game::engine::copy_five_words> mem_copy5_words{};
inline constexpr GameFunction<0x0C026A00, game::engine::read_timer_counter> timer_read_tcnt0{};
inline constexpr GameFunction<0x0C027580, game::engine::random_next> rand_next{};
inline constexpr GameFunction<0x0C0275C0, game::engine::random_seed> rand_seed{};
inline constexpr GameFunction<0x0C03034C, game::engine::function_table_address> util_get_ptr_table{};
inline constexpr GameFunction<0x0C03036C, game::engine::to_upper_char> str_toupper_char{};
inline constexpr GameFunction<0x0C030380, game::engine::copy_bytes> mem_copy_bytes{};
inline constexpr GameFunction<0x0C031786, game::engine::store_word_by_index> util_store_word_idx{};
inline constexpr GameFunction<0x0C031D1C, game::engine::read_timer_counter> tmr_read_counter0{};
}  // namespace vs2::game::call

// system_calls.cpp
namespace vs2::game::engine {
uint32_t device_open_file(uint32_t name, uint32_t table);
uint32_t device_status_word();
uint32_t reset_timer_record();
uint32_t timer_sample();
int32_t compare_strings(uint32_t a, uint32_t b);
uint32_t gd_call_0(uint32_t a, uint32_t b);
uint32_t gd_call_1(uint32_t a, uint32_t b);
uint32_t gd_call_3(uint32_t a, uint32_t b);
uint32_t gd_check_drive(uint32_t status);
int32_t sys_info_digit_index();
uint32_t sys_bios_read_info();
uint32_t system_info_init();
uint32_t system_info_block();
uint32_t parse_blocks(uint32_t a, uint32_t b);
uint32_t apply_part_attributes(uint32_t head);
uint32_t release_part_textures(uint32_t model);
uint32_t port_d_bits_8_9();
uint32_t flash_info(uint32_t partition, uint32_t out);
uint32_t flash_call_1(uint32_t a, uint32_t b, uint32_t c);
uint32_t flash_write(uint32_t offset, uint32_t source, uint32_t bytes);
void clear_misc_word();
int ratio_round_up(float a, float b);
void fatal_check_drive_state();
uint32_t ta_guarded_call(uint32_t a, uint32_t b);
int frame_flush_and_reset_timer();
void gd_error_to_status();
void frame_flush_and_finish();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C021E32, game::engine::device_open_file> gd_dev_call_3c{};
inline constexpr GameFunction<0x0C021EE8, game::engine::device_status_word> gd_dev_call_54{};
inline constexpr GameFunction<0x0C0267D0, game::engine::reset_timer_record> engine_reset_timer_record{};
inline constexpr GameFunction<0x0C026A30, game::engine::timer_sample> timer_sample{};
inline constexpr GameFunction<0x0C02FCC8, game::engine::compare_strings> util_fill_record_wrap{};
inline constexpr GameFunction<0x0C02FCF0, game::engine::gd_call_0> gd_bios_call_0{};
inline constexpr GameFunction<0x0C02FD04, game::engine::gd_call_1> gd_bios_call_1{};
inline constexpr GameFunction<0x0C02FD2C, game::engine::gd_call_3> gd_bios_call_3{};
inline constexpr GameFunction<0x0C02FD40, game::engine::gd_check_drive> gd_check_drive{};
inline constexpr GameFunction<0x0C032454, game::engine::sys_info_digit_index> sys_info_digit_index{};
inline constexpr GameFunction<0x0C036E74, game::engine::sys_bios_read_info> sys_bios_read_info{};
inline constexpr GameFunction<0x0C036EF0, game::engine::system_info_init> sys_bios_call_0{};
inline constexpr GameFunction<0x0C036F18, game::engine::system_info_block> sys_bios_call_3{};
inline constexpr GameFunction<0x0C03B4D0, game::engine::parse_blocks> asset_parse_wrap_until_cursor_zero{};
inline constexpr GameFunction<0x0C03B630, game::engine::apply_part_attributes> gfx_apply_part_attributes{};
inline constexpr GameFunction<0x0C03B7A0, game::engine::release_part_textures> gfx_release_part_textures{};
inline constexpr GameFunction<0x0C03ECFC, game::engine::port_d_bits_8_9> engine_port_d_bits_8_9{};
inline constexpr GameFunction<0x0C03F350, game::engine::flash_info> bios_call_index0{};
inline constexpr GameFunction<0x0C03F364, game::engine::flash_call_1> bios_call_index1{};
inline constexpr GameFunction<0x0C03F378, game::engine::flash_write> bios_flash_write{};
inline constexpr GameFunction<0x0C0EF106, game::engine::clear_misc_word> player_action_latch_word_clear{};
inline constexpr GameFunction<0x0C109E6A, game::engine::ratio_round_up> ratio_round_up{};
inline constexpr GameFunction<0x0C10D9B8, game::engine::fatal_check_drive_state> fatal_check_drive_state{};
inline constexpr GameFunction<0x0C1220D2, game::engine::ta_guarded_call> ta_guarded_call{};
inline constexpr GameFunction<0x0C122468, game::engine::frame_flush_and_reset_timer> gfx_flush_and_reset_timer{};
inline constexpr GameFunction<0x0C1224E4, game::engine::gd_error_to_status> gd_error_to_status{};
inline constexpr GameFunction<0x0C1259A0, game::engine::frame_flush_and_finish> gfx_flush_and_finish{};
}  // namespace vs2::game::call

// system_setup.cpp
namespace vs2::game::engine {
uint32_t combined_drive_status();
void hardware_init();
void get_clock_year_month_day(uint32_t& year_out, uint32_t& month_out, uint32_t& day_out);
uint32_t ta_guarded_pair(uint32_t first, uint32_t second);
uint32_t slot_is_not_busy(uint32_t slot);
void reset_timers();
uint32_t map_drive_status_to_error(uint32_t mode);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03248E, game::engine::combined_drive_status> sys_combined_drive_status{};
inline constexpr GameFunction<0x0C04993C, game::engine::hardware_init> sys_hardware_init{};
inline constexpr GameFunction<0x0C10A13A, game::engine::get_clock_year_month_day> engine_get_clock_year_month_day{};
inline constexpr GameFunction<0x0C1220E0, game::engine::ta_guarded_pair> engine_ta_guarded_pair{};
inline constexpr GameFunction<0x0C1222A4, game::engine::slot_is_not_busy> file_is_open{};
inline constexpr GameFunction<0x0C122430, game::engine::reset_timers> task_reset_timers{};
inline constexpr GameFunction<0x0C12249C, game::engine::map_drive_status_to_error> gd_map_error_code{};
}  // namespace vs2::game::call

// table_helpers.cpp
namespace vs2::game::engine {
uint32_t bcd_to_binary(uint32_t bcd);
int clear_flag_triplet();
int clear_flag_triplet();
void reset_particles_and_foot_tracks();
void reset_record_defaults(uint32_t record_address);
void gather_points(uint32_t model_address, uint32_t vertices, int32_t count);
void load_vertex_sets(uint32_t source);
int clear_slots(uint32_t record);
void clear_slot_word(uint32_t slot);
void copy_words_counted(uint32_t destination, uint32_t source, uint32_t count);
void copy_384_words(uint32_t source, uint32_t destination);
void store_row_masks(uint32_t row, uint32_t second, uint32_t third, uint32_t fourth, uint32_t fifth);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C093CF2, game::engine::bcd_to_binary> util_bcd_to_int{};
inline constexpr GameFunction<0x0C095598, game::engine::clear_flag_triplet> util_clear_flag_triplet{};
inline constexpr GameFunction<0x0C0955A4, game::engine::clear_flag_triplet> util_clear_flag_triplet_thunk{};
inline constexpr GameFunction<0x0C0955CC, game::engine::reset_particles_and_foot_tracks> engine_reset_particles_and_foot_tracks{};
inline constexpr GameFunction<0x0C0AD772, game::engine::reset_record_defaults> ai_reset_slot_record{};
inline constexpr GameFunction<0x0C0CBE30, game::engine::gather_points> engine_gather_model_points{};
inline constexpr GameFunction<0x0C0CBEB4, game::engine::load_vertex_sets> engine_load_vertex_sets{};
inline constexpr GameFunction<0x0C0CC0AC, game::engine::clear_slots> util_clear_slots{};
inline constexpr GameFunction<0x0C0CD32C, game::engine::clear_slot_word> engine_clear_slot_word{};
inline constexpr GameFunction<0x0C0CDA18, game::engine::copy_words_counted> mem_copy_words{};
inline constexpr GameFunction<0x0C10C6E6, game::engine::copy_384_words> util_copy_words_384{};
inline constexpr GameFunction<0x0C11553C, game::engine::store_row_masks> util_store_row_shifted4{};
}  // namespace vs2::game::call

// table_init.cpp
namespace vs2::game::engine {
void init_slot_table(ContextPointer work_area);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10A8DC, game::engine::init_slot_table> init_slot_table{};
}  // namespace vs2::game::call

// tasks.cpp
namespace vs2::game::engine {
void task_manager_tick_global();
void task_state_reset();
uint32_t task_manager_create(uint32_t entry);
uint32_t task_yield();
uint32_t boot_init_stage();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F312, game::engine::task_manager_tick_global> task_manager_tick_thunk{};
inline constexpr GameFunction<0x0C043700, game::engine::task_state_reset> engine_task_state_reset{};
inline constexpr GameFunction<0x0C043720, game::engine::task_manager_create> task_manager_create{};
inline constexpr GameFunction<0x0C043A28, game::engine::task_yield> task_yield{};
inline constexpr GameFunction<0x0C04997A, game::engine::boot_init_stage> engine_boot_init_stage{};
}  // namespace vs2::game::call

// team_pair.cpp
namespace vs2::game::engine {
void pick_team_pair(int8_t& first, int8_t& second, ContextPointer context);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A515C, game::engine::pick_team_pair> rand_pick_team_pair{};
}  // namespace vs2::game::call

// texture_block_pair.cpp
namespace vs2::game::engine {
int32_t tex_alloc_bank_pair(int32_t size, uint32_t first, uint32_t second);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C054F40, game::engine::tex_alloc_bank_pair> tex_alloc_bank_pair{};
}  // namespace vs2::game::call

// timer_counter_diff.cpp
namespace vs2::game::engine {
uint32_t timer_counter_difference(uint32_t later, uint32_t earlier);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031D32, game::engine::timer_counter_difference> tmr_read_counter0_diff{};
}  // namespace vs2::game::call

// transforms.cpp
namespace vs2::game::engine {
void update_object_transforms();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C045680, game::engine::update_object_transforms> object_transforms_update{};
}  // namespace vs2::game::call

// value_steps.cpp
namespace vs2::game::engine {
uint32_t step_toward_u16(uint32_t current, uint32_t target, int32_t limit);
uint32_t step_toward(uint32_t current, uint32_t target, int32_t limit);
int not_greater_u32(uint32_t a, uint32_t b);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05AB7C, game::engine::step_toward_u16> s16_step_toward_masked{};
inline constexpr GameFunction<0x0C05ABAA, game::engine::step_toward> s16_step_toward{};
inline constexpr GameFunction<0x0C0793AE, game::engine::not_greater_u32> util_ge_u32{};
}  // namespace vs2::game::call

// word_byte_swap.cpp
namespace vs2::game::engine {
uint32_t swap_word_bytes(uint32_t words, uint32_t count);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C05AB68, game::engine::swap_word_bytes> util_swap_bytes_loop{};
}  // namespace vs2::game::call

// word_copy.cpp
namespace vs2::game::engine {
int32_t copy_counted_words(uint32_t source, uint32_t destination, int32_t bytes);
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F420, game::engine::copy_counted_words> util_copy_words_n{};
}  // namespace vs2::game::call

// work_globals.cpp
namespace vs2::game::engine {
void init_work_globals();
}  // namespace vs2::game::engine
namespace vs2::game::call {
inline constexpr GameFunction<0x0C10D218, game::engine::init_work_globals> game_init_work_globals{};
}  // namespace vs2::game::call
