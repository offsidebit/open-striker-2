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

// maple.cpp
namespace vs2::game::input {
void snapshot_ports();
uint32_t shadow_port_entry(uint32_t index);
int set_busy_flag();
uint32_t device_entry(uint32_t index);
uint32_t request_entry(uint32_t index);
void set_byte_order_flag(uint32_t value);
uint32_t status_word();
int ring_advance(int32_t count);
int set_done_flag();
int32_t fill_words(uint32_t address, uint32_t value, int32_t count);
uint32_t mask_to_28_bits(uint32_t address);
void set_dma_base();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030A46, game::input::snapshot_ports> maple_snapshot_ports{};
inline constexpr GameFunction<0x0C0310EE, game::input::shadow_port_entry> maple_get_port_entry{};
inline constexpr GameFunction<0x0C03D6C4, game::input::set_busy_flag> maple_set_busy_flag{};
inline constexpr GameFunction<0x0C03D868, game::input::device_entry> maple_get_device_entry{};
inline constexpr GameFunction<0x0C03D87A, game::input::request_entry> maple_get_request_entry{};
inline constexpr GameFunction<0x0C03D930, game::input::set_byte_order_flag> maple_set_flag_10c4{};
inline constexpr GameFunction<0x0C03DA14, game::input::status_word> maple_get_status_word{};
inline constexpr GameFunction<0x0C03DCB4, game::input::ring_advance> maple_ring_advance{};
inline constexpr GameFunction<0x0C03EC9C, game::input::set_done_flag> maple_set_done_flag{};
inline constexpr GameFunction<0x0C03ECB0, game::input::fill_words> maple_fill_words{};
inline constexpr GameFunction<0x0C03ECC6, game::input::mask_to_28_bits> maple_mask_addr_28{};
inline constexpr GameFunction<0x0C03ECD0, game::input::set_dma_base> maple_set_dma_base{};
}  // namespace vs2::game::call

// maple_commands.cpp
namespace vs2::game::input {
uint32_t get_media_info_and_poll(uint32_t port, uint32_t sub_port, uint32_t flags);
uint32_t block_read_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
uint32_t block_write_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                              uint32_t data, uint32_t dataWords);
uint32_t get_last_error_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
int32_t get_media_info_locked(uint32_t port, uint32_t sub_port, uint32_t flags);
uint32_t send_get_media_info(uint32_t port, uint32_t sub_port, uint32_t flags);
int32_t block_read_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
uint32_t send_block_read(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
int32_t block_write_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                           uint32_t data, uint32_t dataWords);
uint32_t send_block_write(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                          uint32_t data, uint32_t dataWords);
int32_t get_last_error_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
uint32_t send_get_last_error(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03121A, game::input::get_media_info_and_poll> maple_cmd_getminfo_poll{};
inline constexpr GameFunction<0x0C031260, game::input::block_read_and_poll> maple_block_read_and_poll{};
inline constexpr GameFunction<0x0C03128C, game::input::block_write_and_poll> maple_block_write_and_poll{};
inline constexpr GameFunction<0x0C0312C0, game::input::get_last_error_and_poll> maple_get_last_error_and_poll{};
inline constexpr GameFunction<0x0C03E99C, game::input::get_media_info_locked> mpdrv_set_getminfo{};
inline constexpr GameFunction<0x0C03E9C8, game::input::send_get_media_info> maple_cmd_send_cmd10{};
inline constexpr GameFunction<0x0C03E9EE, game::input::block_read_locked> maple_block_read_locked{};
inline constexpr GameFunction<0x0C03EA20, game::input::send_block_read> maple_cmd_send_cmd11{};
inline constexpr GameFunction<0x0C03EA4E, game::input::block_write_locked> maple_block_write_locked{};
inline constexpr GameFunction<0x0C03EA88, game::input::send_block_write> maple_cmd_send_cmd12{};
inline constexpr GameFunction<0x0C03EAB8, game::input::get_last_error_locked> maple_get_last_error_locked{};
inline constexpr GameFunction<0x0C03EAEA, game::input::send_get_last_error> maple_cmd_send_cmd13{};
}  // namespace vs2::game::call

// maple_condition_command.cpp
namespace vs2::game::input {
uint32_t maple_send_condition_and_poll(uint32_t port, uint32_t condition, uint32_t a, uint32_t b);
uint32_t maple_send_condition_locked(uint32_t port, uint32_t condition, uint32_t a, uint32_t b);
uint32_t maple_send_condition(uint32_t port, uint32_t condition, uint32_t a, uint32_t b);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031338, game::input::maple_send_condition_and_poll> maple_mpdrv_extra_call_checked{};
inline constexpr GameFunction<0x0C03EC08, game::input::maple_send_condition_locked> maple_frame_wait_retry{};
inline constexpr GameFunction<0x0C03EC44, game::input::maple_send_condition> maple_wait_flag_clear{};
}  // namespace vs2::game::call

// maple_context_reset.cpp
namespace vs2::game::input {
void reset_ports_and_rings();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03DA3C, game::input::reset_ports_and_rings> maple_reset_ports_and_rings{};
}  // namespace vs2::game::call

// maple_context_words.cpp
namespace vs2::game::input {
uint32_t context_word_10c0_high();
uint32_t context_word_10cc();
uint32_t context_word_10d0();
uint32_t context_word_10c8();
uint32_t context_word_10d8();
uint32_t context_word_10e4();
uint32_t context_word_10dc();
uint32_t context_word_0fbc();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D920, game::input::context_word_10c0_high> maple_ctx_load_10c0{};
inline constexpr GameFunction<0x0C03D952, game::input::context_word_10cc> maple_ctx_load_10cc{};
inline constexpr GameFunction<0x0C03D966, game::input::context_word_10d0> maple_ctx_load_10d0{};
inline constexpr GameFunction<0x0C03D992, game::input::context_word_10c8> maple_ctx_load_10c8{};
inline constexpr GameFunction<0x0C03D9A6, game::input::context_word_10d8> maple_ctx_load_10d8{};
inline constexpr GameFunction<0x0C03D9C0, game::input::context_word_10e4> maple_ctx_load_10e4{};
inline constexpr GameFunction<0x0C03D9DE, game::input::context_word_10dc> maple_ctx_load_10dc{};
inline constexpr GameFunction<0x0C03DA28, game::input::context_word_0fbc> maple_ctx_load_0fbc{};
}  // namespace vs2::game::call

// maple_device_entry.cpp
namespace vs2::game::input {
uint32_t device_entry_word32_equals(uint32_t index, uint32_t value);
uint32_t device_entry_byte12_get(uint32_t index);
uint32_t device_entry_byte13_set(uint32_t index);
uint32_t context_byte_order_flag();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D8D0, game::input::device_entry_word32_equals> maple_device_entry_word32_equals{};
inline constexpr GameFunction<0x0C03D8F4, game::input::device_entry_byte12_get> maple_device_entry_byte12_get{};
inline constexpr GameFunction<0x0C03D904, game::input::device_entry_byte13_set> maple_device_entry_byte13_set{};
inline constexpr GameFunction<0x0C03D93E, game::input::context_byte_order_flag> maple_ctx_load_10c4{};
}  // namespace vs2::game::call

// maple_device_info.cpp
namespace vs2::game::input {
int32_t parse_device_info(uint32_t record, uint32_t /*unused*/, uint32_t reply);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03E682, game::input::parse_device_info> maple_parse_device_info{};
}  // namespace vs2::game::call

// maple_dispatch.cpp
namespace vs2::game::input {
uint32_t dispatch_port_requests();
uint32_t send_command_4(uint32_t port);
uint32_t send_command_3(uint32_t port);
uint32_t send_command_2(uint32_t port);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D3B0, game::input::dispatch_port_requests> maple_dispatch_port_requests{};
inline constexpr GameFunction<0x0C03E8FC, game::input::send_command_4> maple_cmd_send_cmd4{};
inline constexpr GameFunction<0x0C03E940, game::input::send_command_3> maple_cmd_send_cmd3{};
inline constexpr GameFunction<0x0C03E984, game::input::send_command_2> maple_cmd_send_cmd2{};
}  // namespace vs2::game::call

// maple_driver_start.cpp
namespace vs2::game::input {
uint32_t prepare_command_record(uint32_t port, uint32_t callback, uint32_t count);
int32_t send_cmd10_checked(uint32_t port, uint32_t function, uint32_t count, uint32_t callback);
uint32_t start_driver(uint32_t ports, uint32_t buffers, uint32_t sendBuffer, uint32_t count);
uint32_t wait_for_hardware_idle();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031800, game::input::prepare_command_record> maple_cmd_common_prepare{};
inline constexpr GameFunction<0x0C031A30, game::input::send_cmd10_checked> maple_cmd_send_cmd10_checked{};
inline constexpr GameFunction<0x0C03D194, game::input::start_driver> maple_scan_all_ports{};
inline constexpr GameFunction<0x0C03D77C, game::input::wait_for_hardware_idle> maple_timer_wait_counter{};
}  // namespace vs2::game::call

// maple_frame_build.cpp
namespace vs2::game::input {
uint32_t maple_build_frame(uint32_t port, uint32_t code, uint32_t data, int32_t count, uint32_t data2, int32_t count2);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03DF70, game::input::maple_build_frame> maple_build_port_frames{};
}  // namespace vs2::game::call

// maple_frame_dispatch.cpp
namespace vs2::game::input {
int32_t mpdrv_frame_recv_main();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D6DA, game::input::mpdrv_frame_recv_main> mpdrv_frame_recv_main{};
}  // namespace vs2::game::call

// maple_frame_start.cpp
namespace vs2::game::input {
int32_t maple_begin_frame();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D4B2, game::input::maple_begin_frame> maple_begin_frame{};
}  // namespace vs2::game::call

// maple_init.cpp
namespace vs2::game::input {
uint32_t maple_init_context(uint32_t send_buffer, uint32_t /*unused*/, uint32_t receive_buffer);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D070, game::input::maple_init_context> maple_init_context{};
}  // namespace vs2::game::call

// maple_poll.cpp
namespace vs2::game::input {
int32_t poll_frame_state();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030C44, game::input::poll_frame_state> maple_poll_frame_state{};
}  // namespace vs2::game::call

// maple_port_release_scan.cpp
namespace vs2::game::input {
uint32_t maple_port_release_scan();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030E22, game::input::maple_port_release_scan> maple_port_touch_scan{};
}  // namespace vs2::game::call

// maple_receive.cpp
namespace vs2::game::input {
int edge_flags(uint32_t /*unused*/, uint32_t port, uint32_t status, uint32_t frame);
int clear_port_info(uint32_t port);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03E4AE, game::input::edge_flags> maple_recv_edge_flags{};
inline constexpr GameFunction<0x0C03E7D8, game::input::clear_port_info> maple_port_clear_info{};
}  // namespace vs2::game::call

// maple_report.cpp
namespace vs2::game::input {
void maple_report(PrintfWords message);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03D820, game::input::maple_report> maple_device_entry_or_null{};
}  // namespace vs2::game::call

// maple_send.cpp
namespace vs2::game::input {
uint32_t maple_send_command(uint32_t port, uint32_t code, uint32_t arguments, int32_t count, uint32_t extra,
                            int32_t extraCount);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03DCF8, game::input::maple_send_command> maple_send_command{};
}  // namespace vs2::game::call

// maple_service.cpp
namespace vs2::game::input {
int32_t service_poll();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030EEC, game::input::service_poll> maple_service_poll{};
}  // namespace vs2::game::call

// maple_setup.cpp
namespace vs2::game::input {
void init_state();
uint32_t maple_set_context_init(uint32_t receive_buffer, uint32_t send_buffer);
void reset_tables(uint32_t context, uint32_t second, uint32_t third);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C030A88, game::input::init_state> maple_init_state{};
inline constexpr GameFunction<0x0C030B9C, game::input::maple_set_context_init> maple_set_context_init{};
inline constexpr GameFunction<0x0C031D40, game::input::reset_tables> maple_reset_tables{};
}  // namespace vs2::game::call

// maple_tables_reset.cpp
namespace vs2::game::input {
void tables_reset_masked(uint32_t argument);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1232C0, game::input::tables_reset_masked> maple_tables_reset_masked{};
}  // namespace vs2::game::call

// maple_unit_receive.cpp
namespace vs2::game::input {
int32_t maple_recv_status_byte_edges(uint32_t port);
int32_t maple_receive_unit(int32_t unit, int32_t port);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03E23E, game::input::maple_recv_status_byte_edges> maple_recv_status_byte_edges{};
inline constexpr GameFunction<0x0C03E304, game::input::maple_receive_unit> maple_receive_unit{};
}  // namespace vs2::game::call

// maple_unit_state.cpp
namespace vs2::game::input {
int32_t update_unit_state(uint32_t unit_bit, uint32_t masks, uint32_t port, uint32_t status_address, uint32_t frame);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03E550, game::input::update_unit_state> maple_update_unit_state{};
}  // namespace vs2::game::call

// pad.cpp
namespace vs2::game::input {
void pad_fill_status(uint32_t status_address);
uint32_t pad_map_status_code(uint32_t, uint32_t, uint32_t record);
uint32_t pad_slot_entry(uint32_t index);
int decode_status_a(uint32_t frame_address);
int read_status_word(uint32_t record_address, uint32_t source);
void refresh_port_summaries();
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031EC4, game::input::pad_fill_status> maple_fill_pad_status{};
inline constexpr GameFunction<0x0C03210A, game::input::pad_map_status_code> maple_map_status_code{};
inline constexpr GameFunction<0x0C032270, game::input::pad_slot_entry> pad_get_slot_entry{};
inline constexpr GameFunction<0x0C03E40A, game::input::decode_status_a> maple_decode_attached_status{};
inline constexpr GameFunction<0x0C03E450, game::input::read_status_word> maple_read_status_word{};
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

// pad_status_button_bits.cpp
namespace vs2::game::input {
uint32_t pad_status_button_bits(uint32_t status);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C032098, game::input::pad_status_button_bits> pad_parse_status_button_bits{};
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
int32_t read_port_info(uint32_t out_address, uint32_t request);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C031454, game::input::read_port_info> pad_read_port_info_five_fields{};
}  // namespace vs2::game::call

// ports.cpp
namespace vs2::game::input {
void dma_start_frame();
uint32_t touch_request_entry(uint32_t index);
int port_read_info(uint32_t output_address, uint32_t port);
uint32_t pad_operation(uint32_t operation);
int check_ready();
uint32_t send_command_9(uint32_t port, uint32_t argument);
uint32_t send_command_1(uint32_t port);
int port_is_ready(uint32_t slot);
int port_can_start(uint32_t slot);
uint32_t port_info_record(uint32_t slot);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03096A, game::input::dma_start_frame> maple_dma_start_frame{};
inline constexpr GameFunction<0x0C031102, game::input::touch_request_entry> maple_touch_request_entry{};
inline constexpr GameFunction<0x0C031522, game::input::port_read_info> pad_read_port_info_from_kddevgetfd{};
inline constexpr GameFunction<0x0C0316F2, game::input::pad_operation> pad_op_dispatch{};
inline constexpr GameFunction<0x0C03D682, game::input::check_ready> maple_check_ready{};
inline constexpr GameFunction<0x0C03E856, game::input::send_command_9> maple_cmd_send_cmd9{};
inline constexpr GameFunction<0x0C03E8B8, game::input::send_command_1> maple_cmd_send_cmd1{};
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

// vibration_info_callback.cpp
namespace vs2::game::input {
int32_t parse_vibration_reply(uint32_t /*unused*/, uint32_t /*unused*/, uint32_t reply, uint32_t status, uint32_t out,
                              uint32_t nibble);
}  // namespace vs2::game::input
namespace vs2::game::call {
inline constexpr GameFunction<0x0C03712C, game::input::parse_vibration_reply> vibration_parse_reply{};
}  // namespace vs2::game::call

// vibration_send.cpp
namespace vs2::game::input {
int32_t vibration_start(uint32_t unit, uint32_t parameters);
int32_t vibration_send_params(uint32_t unit, uint32_t entries, uint32_t count);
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
