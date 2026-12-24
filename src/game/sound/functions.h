// Functions of src/game/sound that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// bank_request.cpp
namespace vs2::game::sound {
void sound_bank_request(uint32_t bank);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C124964, game::sound::sound_bank_request> sound_bank_request{};
}  // namespace vs2::game::call

// byte_queues.cpp
namespace vs2::game::sound {
void queues_reset();
void queue_push_bytes(uint32_t select, int32_t count, uint32_t value);
void queue_push_pattern_7351(uint32_t select, int32_t count);
void queue_push_pattern_22_6(uint32_t select, int32_t count);
void queue_push_pattern_f6_e6(uint32_t select, int32_t count);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0765CA, game::sound::queues_reset> snd_queues_reset{};
inline constexpr GameFunction<0x0C076600, game::sound::queue_push_bytes> snd_queue_push_bytes{};
inline constexpr GameFunction<0x0C0766C0, game::sound::queue_push_pattern_7351> snd_queue_push_pattern_7351{};
inline constexpr GameFunction<0x0C07674A, game::sound::queue_push_pattern_22_6> snd_queue_push_pattern_22_6{};
inline constexpr GameFunction<0x0C0767A0, game::sound::queue_push_pattern_f6_e6> snd_queue_push_pattern_f6_e6{};
}  // namespace vs2::game::call

// command_ring.cpp
namespace vs2::game::sound {
void log_command(uint32_t command, uint32_t param);
uint32_t log_command_full(uint32_t command, uint32_t argument, uint32_t paramA, uint32_t paramC, uint32_t paramB);
void command_frame_tick();
int channel_load_sound(uint32_t sound, uint32_t channel, uint32_t flags);
void channel_release(uint32_t channel);
void sound_command(uint32_t command, int32_t value);
uint32_t send_global_10a4(uint32_t channel, uint32_t value);
void sound_send_global(int32_t id);
void sound_send_channels(int32_t id);
void broadcast_10a5(uint32_t value);
void broadcast_a6(uint32_t value);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1241AC, game::sound::log_command> snd_log_command{};
inline constexpr GameFunction<0x0C12422A, game::sound::log_command_full> snd_log_command_3p{};
inline constexpr GameFunction<0x0C124672, game::sound::command_frame_tick> snd_command_frame_tick{};
inline constexpr GameFunction<0x0C1246BC, game::sound::channel_load_sound> snd_channel_load_sound{};
inline constexpr GameFunction<0x0C124834, game::sound::channel_release> snd_channel_release{};
inline constexpr GameFunction<0x0C124A2C, game::sound::sound_command> sound_command{};
inline constexpr GameFunction<0x0C124EC4, game::sound::send_global_10a4> snd_send_global_10a4{};
inline constexpr GameFunction<0x0C124F28, game::sound::sound_send_global> snd_send_global{};
inline constexpr GameFunction<0x0C124FF4, game::sound::sound_send_channels> snd_send_channels{};
inline constexpr GameFunction<0x0C1250F8, game::sound::broadcast_10a5> snd_broadcast_command_10a5{};
inline constexpr GameFunction<0x0C12517E, game::sound::broadcast_a6> snd_broadcast_command_a6{};
}  // namespace vs2::game::call

// commands.cpp
namespace vs2::game::sound {
int voice_command(uint32_t voice, uint32_t code, uint32_t value);
int channel_command(uint32_t channel, uint32_t code, uint32_t value);
int global_command(uint32_t channel, uint32_t code, uint32_t value);
void delayed_effect_tick();
uint32_t object_update(uint32_t object, uint32_t second);
void voice_cue_tick();
void cue_command_8();
void cue_reset_7();
void cue_command_12(uint32_t argument);
void cue_reset_main();
void play_effect_a(uint32_t bank);
void play_effect_b(uint32_t bank);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02E956, game::sound::voice_command> snd_voice_command{};
inline constexpr GameFunction<0x0C02EA96, game::sound::channel_command> snd_channel_command{};
inline constexpr GameFunction<0x0C02EB68, game::sound::global_command> snd_global_command{};
inline constexpr GameFunction<0x0C094EE2, game::sound::delayed_effect_tick> snd_delayed_effect_tick{};
inline constexpr GameFunction<0x0C0ED754, game::sound::object_update> snd_object_update{};
inline constexpr GameFunction<0x0C115F24, game::sound::voice_cue_tick> voice_cue_tick{};
inline constexpr GameFunction<0x0C115F4A, game::sound::cue_command_8> snd_cue_cmd_8{};
inline constexpr GameFunction<0x0C115F6A, game::sound::cue_reset_7> snd_cue_reset_7{};
inline constexpr GameFunction<0x0C115F88, game::sound::cue_command_12> snd_cue_cmd_12{};
inline constexpr GameFunction<0x0C115F9A, game::sound::cue_reset_main> snd_cmd_reset_main{};
inline constexpr GameFunction<0x0C11603E, game::sound::play_effect_a> snd_play_se_command_2{};
inline constexpr GameFunction<0x0C116052, game::sound::play_effect_b> snd_play_se_command_3{};
}  // namespace vs2::game::call

// driver_init.cpp
namespace vs2::game::sound {
void sound_system_init(uint32_t parameter_c, uint32_t parameter_a, uint32_t parameter_b, uint32_t load_argument);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1242D8, game::sound::sound_system_init> sound_system_init{};
}  // namespace vs2::game::call

// log_dump.cpp
namespace vs2::game::sound {
void log_ring_dump();
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C1243F4, game::sound::log_ring_dump> snd_log_ring_dump{};
}  // namespace vs2::game::call

// slot_release.cpp
namespace vs2::game::sound {
void release_side_records(ContextPointer context, uint32_t side);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115CA8, game::sound::release_side_records> snd_release_slots{};
}  // namespace vs2::game::call

// slot_tables.cpp
namespace vs2::game::sound {
void register_record_slots(uint32_t first, uint32_t second, uint32_t selector, uint32_t mode);
void release_record_slots(uint32_t first, uint32_t second, uint32_t selector, uint32_t mode);
void send_stop_all_command();
uint32_t send_voice_set_command(uint32_t selector);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115D8A, game::sound::register_record_slots> snd_slots_register{};
inline constexpr GameFunction<0x0C115E44, game::sound::release_record_slots> snd_slots_release{};
inline constexpr GameFunction<0x0C115F5A, game::sound::send_stop_all_command> snd_send_stop_all{};
inline constexpr GameFunction<0x0C12436C, game::sound::send_voice_set_command> snd_send_voice_set{};
}  // namespace vs2::game::call

// slots.cpp
namespace vs2::game::sound {
int poll_busy();
int check_slot_header(uint32_t name, int32_t index);
int32_t slot_assign(int32_t index, uint32_t value, int32_t byte_count, uint32_t& later_total);
int slot_status(int32_t index);
uint32_t slot_release(int32_t index, uint32_t byte_count, uint32_t& later_total);
int queue_command(uint32_t command);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02E0B4, game::sound::poll_busy> snd_poll_busy{};
inline constexpr GameFunction<0x0C02E0C6, game::sound::check_slot_header> snd_check_slot_header{};
inline constexpr GameFunction<0x0C02E15C, game::sound::slot_assign> snd_slot_assign{};
inline constexpr GameFunction<0x0C02E23A, game::sound::slot_status> snd_slot_status{};
inline constexpr GameFunction<0x0C02E274, game::sound::slot_release> snd_slot_release{};
inline constexpr GameFunction<0x0C02EC34, game::sound::queue_command> snd_queue_command{};
}  // namespace vs2::game::call

// sound_ram.cpp
namespace vs2::game::sound {
int32_t aica_range_command(uint32_t source, uint32_t destination, uint32_t bytes);
int32_t driver_boot(uint32_t image, uint32_t ramMode);
int32_t slot_upload(uint32_t bank, uint32_t slot);
int32_t slot_unload(uint32_t slot);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C02E060, game::sound::aica_range_command> snd_aica_range_command{};
inline constexpr GameFunction<0x0C02E320, game::sound::driver_boot> snd_driver_boot{};
inline constexpr GameFunction<0x0C02E4B0, game::sound::slot_upload> snd_slot_upload{};
inline constexpr GameFunction<0x0C02E82C, game::sound::slot_unload> snd_slot_unload{};
}  // namespace vs2::game::call

// team_voice_records.cpp
namespace vs2::game::sound {
void reload_team_voice_records(ContextPointer context);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115908, game::sound::reload_team_voice_records> match_release_snd_slots{};
}  // namespace vs2::game::call

// time_cues.cpp
namespace vs2::game::sound {
void clock_sprite_cues_update();
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0A58EC, game::sound::clock_sprite_cues_update> clock_sprite_cues_update{};
}  // namespace vs2::game::call

// track_cues.cpp
namespace vs2::game::sound {
void bank_request_cued(int32_t sound);
void play_track_global(int32_t track);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115EF2, game::sound::bank_request_cued> snd_bank_request_cued{};
inline constexpr GameFunction<0x0C116066, game::sound::play_track_global> snd_play_track_global{};
}  // namespace vs2::game::call

// track_play.cpp
namespace vs2::game::sound {
void snd_play_track(int32_t track);
}  // namespace vs2::game::sound
namespace vs2::game::call {
inline constexpr GameFunction<0x0C115FE4, game::sound::snd_play_track> snd_play_track{};
}  // namespace vs2::game::call
