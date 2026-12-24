// Functions of src/game/input that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// buttons.cpp
namespace vs2::game::input {
int32_t button_4_free(ContextPointer control, uint32_t pad);
int32_t button_2_free(ContextPointer control, uint32_t pad);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1157E0, game::input::button_4_free> input_button_4_free{};
inline constexpr GameFunction<0x0C115842, game::input::button_2_free> input_button_2_free{};
}  // namespace vs2::game::call

// device_bus.cpp
namespace vs2::game::input {
uint32_t card_get_media_info(uint32_t unit, uint32_t function, uint32_t partition);
uint32_t card_read(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
uint32_t card_write_phase(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                          uint32_t data, uint32_t dataWords);
uint32_t card_get_last_error(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
uint32_t device_set_condition(uint32_t unit, uint32_t function, uint32_t data, uint32_t dataWords);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03121A, game::input::card_get_media_info> maple_cmd_getminfo_poll{};
inline constexpr GameFunction<0x0C031260, game::input::card_read> maple_block_read_and_poll{};
inline constexpr GameFunction<0x0C03128C, game::input::card_write_phase> maple_block_write_and_poll{};
inline constexpr GameFunction<0x0C0312C0, game::input::card_get_last_error> maple_get_last_error_and_poll{};
inline constexpr GameFunction<0x0C031338, game::input::device_set_condition> maple_mpdrv_extra_call_checked{};
}  // namespace vs2::game::call

// device_entries.cpp
namespace vs2::game::input {
uint32_t shadow_port_entry(uint32_t unit);
uint32_t device_entry(uint32_t unit);
uint32_t request_entry(uint32_t unit);
uint32_t device_entry_word32_equals(uint32_t unit, uint32_t tag);
uint32_t device_entry_byte12_get(uint32_t unit);
uint32_t device_entry_byte13_set(uint32_t unit);
void devices_start(uint32_t argument);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0310EE, game::input::shadow_port_entry> maple_get_port_entry{};
inline constexpr GameFunction<0x0C03D868, game::input::device_entry> maple_get_device_entry{};
inline constexpr GameFunction<0x0C03D87A, game::input::request_entry> maple_get_request_entry{};
inline constexpr GameFunction<0x0C03D8D0, game::input::device_entry_word32_equals> maple_device_entry_word32_equals{};
inline constexpr GameFunction<0x0C03D8F4, game::input::device_entry_byte12_get> maple_device_entry_byte12_get{};
inline constexpr GameFunction<0x0C03D904, game::input::device_entry_byte13_set> maple_device_entry_byte13_set{};
inline constexpr GameFunction<0x0C1232C0, game::input::devices_start> maple_tables_reset_masked{};
}  // namespace vs2::game::call

// pad.cpp
namespace vs2::game::input {
void pad_fill_status(uint32_t status_address);
uint32_t pad_map_status_code(uint32_t, uint32_t, uint32_t record);
uint32_t pad_slot_entry(uint32_t index);
void refresh_port_summaries();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031EC4, game::input::pad_fill_status> maple_fill_pad_status{};
inline constexpr GameFunction<0x0C03210A, game::input::pad_map_status_code> maple_map_status_code{};
inline constexpr GameFunction<0x0C032270, game::input::pad_slot_entry> pad_get_slot_entry{};
inline constexpr GameFunction<0x0C1232F2, game::input::refresh_port_summaries> maple_refresh_port_summaries{};
}  // namespace vs2::game::call

// pad_control.cpp
namespace vs2::game::input {
void pad_ctrl_step(ContextPointer context);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C113B00, game::input::pad_ctrl_step> pad_ctrl_step{};
}  // namespace vs2::game::call

// pad_device_bytes.cpp
namespace vs2::game::input {
void pad_copy_device_bytes(uint32_t slot, uint32_t pad, uint32_t entry, uint32_t request);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03F3A0, game::input::pad_copy_device_bytes> engine_state_step_28{};
}  // namespace vs2::game::call

// pad_merge.cpp
namespace vs2::game::input {
void merge_port_states(ContextPointer context);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115020, game::input::merge_port_states> pad_merge_port_states{};
}  // namespace vs2::game::call

// pad_query.cpp
namespace vs2::game::input {
void pad_query_controller(uint32_t status_address, uint32_t device_address);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0320BA, game::input::pad_query_controller> pad_query_controller{};
}  // namespace vs2::game::call

// pad_status_scan.cpp
namespace vs2::game::input {
void map_status_codes_full();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03213E, game::input::map_status_codes_full> maple_map_status_code_full{};
}  // namespace vs2::game::call

// port_info.cpp
namespace vs2::game::input {
// What a memory card says about itself, unpacked from its function-data word.
struct StorageInfo {
    uint16_t partitions = 0, blockBytes = 0;       // a block is 512 bytes
    uint16_t writePhases = 0, readPhases = 0;      // accesses per block
    uint16_t removable = 0;
};
int32_t read_port_info(StorageInfo& out, uint32_t request);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031454, game::input::read_port_info> pad_read_port_info_five_fields{};
}  // namespace vs2::game::call

// ports.cpp
namespace vs2::game::input {
uint32_t touch_request_entry(uint32_t index);
// The same of a card's screen.
struct ScreenInfo {
    uint16_t first = 0, bytes = 0, third = 0;
    uint8_t fourth = 0, fifth = 0;
};
int port_read_info(ScreenInfo& output, uint32_t info);
int port_is_ready(uint32_t slot);
int port_can_start(uint32_t slot);
uint32_t port_info_record(uint32_t slot);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031102, game::input::touch_request_entry> maple_touch_request_entry{};
inline constexpr GameFunction<0x0C031522, game::input::port_read_info> pad_read_port_info_from_kddevgetfd{};
inline constexpr GameFunction<0x0C03F238, game::input::port_is_ready> io_port_is_ready{};
inline constexpr GameFunction<0x0C03F278, game::input::port_can_start> io_port_can_start{};
inline constexpr GameFunction<0x0C1233B4, game::input::port_info_record> pad_port_get{};
}  // namespace vs2::game::call

// soft_reset.cpp
namespace vs2::game::input {
void check_soft_reset(ContextPointer context);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115578, game::input::check_soft_reset> pad_check_soft_reset{};
}  // namespace vs2::game::call

// status_block.cpp
namespace vs2::game::input {
void parse_status_block(uint32_t record_address, uint32_t status, uint32_t port);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031F02, game::input::parse_status_block> pad_parse_status_block{};
}  // namespace vs2::game::call

// vibration.cpp
namespace vs2::game::input {
void vibration_frame_step(ContextPointer ctx);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C116CFE, game::input::vibration_frame_step> vibration_frame_step{};
}  // namespace vs2::game::call

// vibration_send.cpp
namespace vs2::game::input {
struct VibrationParameters {
    uint8_t unit = 0, flags = 0;
    int8_t power = 0;       // -7 to 7
    uint8_t frequency = 0, increment = 0;
    uint8_t unused[3] = {};
};
int32_t vibration_start(uint32_t unit, VibrationParameters& parameters);
int32_t vibration_send_params(uint32_t unit, VibrationParameters& parameters, uint32_t count);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02418A, game::input::vibration_start> vibration_start{};
inline constexpr GameFunction<0x0C037006, game::input::vibration_send_params> vibration_send_params{};
}  // namespace vs2::game::call

// vibration_unit.cpp
namespace vs2::game::input {
int32_t find_vibration_unit(uint32_t port_argument);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C116C8E, game::input::find_vibration_unit> vibration_find_unit{};
}  // namespace vs2::game::call

// vibration_unit_present.cpp
namespace vs2::game::input {
int32_t vibration_unit_present(uint32_t unit);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C036F2C, game::input::vibration_unit_present> vibration_unit_present{};
}  // namespace vs2::game::call
