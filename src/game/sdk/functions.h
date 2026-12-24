// Functions of src/game/sdk that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// backup_crc.cpp
namespace vs2::game::sdk {
uint32_t bu_calc_crc(uint32_t data, uint32_t size);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023758, game::sdk::bu_calc_crc> buCalcCRC{};
}  // namespace vs2::game::call

// callback_defaults.cpp
namespace vs2::game::sdk {
uint32_t restore_default_callback(uint32_t state, uint32_t index);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C049B78, game::sdk::restore_default_callback> sdk_select_by_index_0_3{};
}  // namespace vs2::game::call

// callback_table_setters.cpp
namespace vs2::game::sdk {
int32_t set_callback_entry_0(uint32_t function, uint32_t argument);
int32_t set_callback_entry_8(uint32_t function);
int32_t set_callback_entry_9(uint32_t function);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C049CFE, game::sdk::set_callback_entry_0> engine_table_entry_set_call{};
inline constexpr GameFunction<0x0C04A03E, game::sdk::set_callback_entry_8> sdk_table_set_entry_8{};
inline constexpr GameFunction<0x0C04A058, game::sdk::set_callback_entry_9> sdk_table_set_entry_9{};
}  // namespace vs2::game::call

// flash_manager.cpp
namespace vs2::game::sdk {
int32_t flash_bitmap_build(int32_t used, uint32_t bitmap, uint32_t blocks);
uint32_t flash_record_drop_if_blank(uint32_t, uint32_t record);
int32_t flash_partition_rewrite(uint32_t managerAddress);
int32_t flash_manager_append_block(uint32_t managerAddress);
int32_t flash_write_step(uint32_t managerAddress);
int32_t fm_mng_read(int32_t block, uint32_t buffer);
int32_t fm_mng_write(int32_t block, uint32_t buffer);
uint32_t flash_manager_status_step();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F4A0, game::sdk::flash_bitmap_build> flash_bitmap_build{};
inline constexpr GameFunction<0x0C03F4F4, game::sdk::flash_record_drop_if_blank> flash_crc16_update{};
inline constexpr GameFunction<0x0C03F628, game::sdk::flash_partition_rewrite> flash_block_checked_op{};
inline constexpr GameFunction<0x0C03F6E4, game::sdk::flash_manager_append_block> flash_manager_append_block{};
inline constexpr GameFunction<0x0C03F804, game::sdk::flash_write_step> flash_block_process{};
inline constexpr GameFunction<0x0C03F9F4, game::sdk::fm_mng_read> fmMngRead{};
inline constexpr GameFunction<0x0C03FA30, game::sdk::fm_mng_write> fmMngWrite{};
inline constexpr GameFunction<0x0C03FA70, game::sdk::flash_manager_status_step> flash_manager_status_step{};
}  // namespace vs2::game::call

// flash_partition_format.cpp
namespace vs2::game::sdk {
int32_t flash_manager_format(uint32_t format);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F968, game::sdk::flash_manager_format> sys_cfg_flash_block_sync{};
}  // namespace vs2::game::call

// gd_device_forwarders.cpp
namespace vs2::game::sdk {
void device_shut_down();
uint32_t device_open_request();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C021DA6, game::sdk::device_shut_down> gd_dev_call_14_and_clear_current{};
inline constexpr GameFunction<0x0C021E78, game::sdk::device_open_request> gd_dev_call_30{};
}  // namespace vs2::game::call

// gdfs.cpp
namespace vs2::game::sdk {
uint32_t gd_fs_get_le4(uint32_t bytes);
void gd_fs_close(uint32_t handle);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020114, game::sdk::gd_fs_get_le4> gdFsGetLE4{};
inline constexpr GameFunction<0x0C021550, game::sdk::gd_fs_close> gdFsClose{};
}  // namespace vs2::game::call

// gdfs_api.cpp
namespace vs2::game::sdk {
int32_t gdfs_start_command_14();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020E1C, game::sdk::gdfs_start_command_14> gdfs_start_request_device_slot_3c_command_14{};
}  // namespace vs2::game::call

// gdfs_device.cpp
namespace vs2::game::sdk {
uint32_t gdfs_device_status_word();
uint32_t gd_select_default_device_and_init(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node);
uint32_t gd_current_device_change_directory(uint32_t path, uint32_t table);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020DE4, game::sdk::gdfs_device_status_word> gdfs_device_get_status_word{};
inline constexpr GameFunction<0x0C021D74, game::sdk::gd_select_default_device_and_init> gd_dev_select_default_and_call_0c{};
inline constexpr GameFunction<0x0C021DDA, game::sdk::gd_current_device_change_directory> gd_dev_call_20{};
}  // namespace vs2::game::call

// gdfs_directory.cpp
namespace vs2::game::sdk {
int32_t gdfs_change_directory_by_path(uint32_t path, uint32_t table);
uint32_t gdfs_open_dir_entry_for_request(uint32_t name, uint32_t table);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0209F6, game::sdk::gdfs_change_directory_by_path> gdfs_change_directory_by_path{};
inline constexpr GameFunction<0x0C020C2C, game::sdk::gdfs_open_dir_entry_for_request> gdfs_open_dir_entry_for_request{};
}  // namespace vs2::game::call

// gdfs_init.cpp
namespace vs2::game::sdk {
int32_t gdfs_init_mount_disc_and_load_root_directory();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02047C, game::sdk::gdfs_init_mount_disc_and_load_root_directory> gdfs_init_mount_disc_and_load_root_directory{};
}  // namespace vs2::game::call

// gdfs_mount_helpers.cpp
namespace vs2::game::sdk {
void gdfs_table_fixup(uint32_t table);
int32_t gdfs_find_in_root(uint32_t name, uint32_t out);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020452, game::sdk::gdfs_table_fixup> gdfs_copy_word_16_to_60_when_first_word_ge_2{};
inline constexpr GameFunction<0x0C020B74, game::sdk::gdfs_find_in_root> gdfs_find_dir_entry_in_root{};
}  // namespace vs2::game::call

// gdfs_request_step.cpp
namespace vs2::game::sdk {
int32_t gdfs_request_state_machine_step();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C020166, game::sdk::gdfs_request_state_machine_step> gdfs_request_state_machine_step{};
}  // namespace vs2::game::call

// gdfs_request_stop.cpp
namespace vs2::game::sdk {
int32_t gdfs_request_stop(uint32_t request);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C021B2E, game::sdk::gdfs_request_stop> gdfs_start_request_with_timer_and_wait{};
}  // namespace vs2::game::call

// gdfs_wait.cpp
namespace vs2::game::sdk {
int32_t gd_fs_wait_complete_req(uint32_t handle);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02144C, game::sdk::gd_fs_wait_complete_req> gdFsWaitCompleteReq{};
}  // namespace vs2::game::call

// hw_finish.cpp
namespace vs2::game::sdk {
uint32_t sy_hw_finish();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04998A, game::sdk::sy_hw_finish> syHwFinish{};
}  // namespace vs2::game::call

// kamui_init.cpp
namespace vs2::game::sdk {
void kmi_initialize_dma();
int32_t pvr_setup_core_registers();
void kmi_initialize_fog();
uint32_t kamui_config_lookup(uint32_t section, uint32_t key, uint32_t fallback);
void kamui_prepare_state();
void kmi_initialize_hardware();
void kmi_initialize_ta();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C054580, game::sdk::kmi_initialize_dma> kmiInitializeDMA{};
inline constexpr GameFunction<0x0C057182, game::sdk::pvr_setup_core_registers> pvr_setup_core_registers{};
inline constexpr GameFunction<0x0C0574A0, game::sdk::kmi_initialize_fog> kmiInitializeFog{};
inline constexpr GameFunction<0x0C057520, game::sdk::kamui_config_lookup> kamui_config_lookup{};
inline constexpr GameFunction<0x0C057584, game::sdk::kamui_prepare_state> kamui_prepare_state{};
inline constexpr GameFunction<0x0C057882, game::sdk::kmi_initialize_hardware> kmiInitializeHardware{};
inline constexpr GameFunction<0x0C059640, game::sdk::kmi_initialize_ta> kmiInitializeTA{};
}  // namespace vs2::game::call

// kamui_memory.cpp
namespace vs2::game::sdk {
int32_t km_load_texture(uint32_t surface, uint32_t texels, uint32_t optionA, uint32_t optionB);
int32_t kmi_fb_alloc(int32_t size, uint32_t surface);
int32_t kmi_tx_alloc(uint32_t size, uint32_t surface);
int32_t kmi_fb_get_free_mem_ex(int32_t& largestFirst, int32_t& largestSecond);
int32_t kmi_fb_sort_queue();
void kmi_purge_memory(uint32_t address, uint32_t size);
int32_t kmi_copy_from_frame_buffer(uint32_t destination, uint32_t source, uint32_t bytes);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04D4DA, game::sdk::km_load_texture> kmLoadTexture{};
inline constexpr GameFunction<0x0C054DC0, game::sdk::kmi_fb_alloc> kmiFBalloc{};
inline constexpr GameFunction<0x0C054FE0, game::sdk::kmi_tx_alloc> kmiTXalloc{};
inline constexpr GameFunction<0x0C055726, game::sdk::kmi_fb_get_free_mem_ex> kmiFBgetfreememEx{};
inline constexpr GameFunction<0x0C0557AE, game::sdk::kmi_fb_sort_queue> kmiFBSortQueue{};
inline constexpr GameFunction<0x0C058ACE, game::sdk::kmi_purge_memory> kmiPurgeMemory{};
inline constexpr GameFunction<0x0C058C42, game::sdk::kmi_copy_from_frame_buffer> kmiCopyFromFrameBuffer{};
}  // namespace vs2::game::call

// kamui_misc.cpp
namespace vs2::game::sdk {
uint32_t kmiConvertUVnum(uint32_t texels);
uint32_t kmiCreateDummyTranslucentObject(uint32_t address, uint32_t base);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04E700, game::sdk::kmiConvertUVnum> kmiConvertUVnum{};
inline constexpr GameFunction<0x0C058E82, game::sdk::kmiCreateDummyTranslucentObject> kmiCreateDummyTranslucentObject{};
}  // namespace vs2::game::call

// kamui_modifier.cpp
namespace vs2::game::sdk {
int32_t use_another_modifier(uint32_t flags);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04B360, game::sdk::use_another_modifier> kmUseAnotherModifier{};
}  // namespace vs2::game::call

// kamui_opaque_dummy.cpp
namespace vs2::game::sdk {
void kmi_set_opaque_dummy();
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04B8A0, game::sdk::kmi_set_opaque_dummy> kmiSetOpaqueDummy{};
}  // namespace vs2::game::call

// kamui_render.cpp
namespace vs2::game::sdk {
int32_t km_set_fog_table(uint32_t table);
int32_t km_set_vsync_callback(uint32_t callback, uint32_t argument);
int32_t km_set_background_plane(uint32_t vertices, uint32_t vertexType);
void kmi_copy_dummy_global_data(uint32_t slotCount);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C028150, game::sdk::km_set_fog_table> kmSetFogTable{};
inline constexpr GameFunction<0x0C049D1A, game::sdk::km_set_vsync_callback> kmSetVSyncCallback{};
inline constexpr GameFunction<0x0C04B020, game::sdk::km_set_background_plane> kmSetBackGroundPlane{};
inline constexpr GameFunction<0x0C050DE0, game::sdk::kmi_copy_dummy_global_data> kmiCopyDummyGlobalData{};
}  // namespace vs2::game::call

// kamui_runtime.cpp
namespace vs2::game::sdk {
int32_t km_change_latency_model(uint32_t singleBuffer, uint32_t latency);
void kmi_ex_callback_func(uint32_t callback, uint32_t argument);
void kmi_register_ph_int_handler(uint32_t handler);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C050400, game::sdk::km_change_latency_model> kmChangeLatencyModel{};
inline constexpr GameFunction<0x0C058A54, game::sdk::kmi_ex_callback_func> kmiExCallBackFunc{};
inline constexpr GameFunction<0x0C058CC0, game::sdk::kmi_register_ph_int_handler> kmiRegisterPhIntHandler{};
}  // namespace vs2::game::call

// kamui_settings.cpp
namespace vs2::game::sdk {
int32_t km_write_fog_table(uint32_t table);
int32_t km_set_palette_mode(uint32_t format);
int32_t km_set_palette_data(uint32_t palette);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C04ADD0, game::sdk::km_write_fog_table> kmSetFogTable_alt{};
inline constexpr GameFunction<0x0C04AE80, game::sdk::km_set_palette_mode> kmSetPaletteMode{};
inline constexpr GameFunction<0x0C04AEA0, game::sdk::km_set_palette_data> kmSetPaletteData{};
}  // namespace vs2::game::call

// katana_vertex_strip.cpp
namespace vs2::game::sdk {
uint32_t tex_free_memory_list(uint32_t firstBank, uint32_t secondBank, uint32_t inBlocks, uint32_t largest);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C055500, game::sdk::tex_free_memory_list> tex_get_free_memory_list{};
}  // namespace vs2::game::call

// peripheral.cpp
namespace vs2::game::sdk {
uint32_t kd_dev_get_fd(uint32_t info, uint32_t function);
int32_t kd_dev_get_controller_info(uint32_t& result, uint32_t info);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0313DA, game::sdk::kd_dev_get_fd> kdDevGetFD{};
inline constexpr GameFunction<0x0C03140A, game::sdk::kd_dev_get_controller_info> kdDevGetControllerInfo{};
}  // namespace vs2::game::call

// system_config.cpp
namespace vs2::game::sdk {
int32_t sy_cfg_set_sound_mode(uint32_t mode);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023D20, game::sdk::sy_cfg_set_sound_mode> syCfgSetSoundMode{};
}  // namespace vs2::game::call

// system_config_language.cpp
namespace vs2::game::sdk {
int32_t sy_cfg_get_default_language(uint32_t out);
}  // namespace vs2::game::sdk
namespace vs2::game::call {
inline constexpr GameFunction<0x0C023E32, game::sdk::sy_cfg_get_default_language> syCfgGetDefaultLanguage{};
}  // namespace vs2::game::call
