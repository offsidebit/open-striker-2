// Jump stubs: functions of the original that only jump to another one, with their arguments.
#include <cstdint>
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "save/functions.h"
#include "sdk/functions.h"

namespace vs2::game::engine {

int32_t slot_responds(uint32_t slot) { return call::save_io_port_can_start_check.tail(slot); }
int32_t slot_check_ready(uint32_t slot) { return call::vmu_slot_check_ready.tail(slot); }
uint32_t slot_hook_set_all(uint32_t callback) { return call::vmu_slot_hook_set_all.tail(callback); }
uint32_t slot_second_hook_set_all(uint32_t callback) { return call::vmu_slot_second_hook_set_all.tail(callback); }

uint32_t device_entry_byte12(uint32_t index) { return call::maple_device_entry_byte12_get.tail(index); }
uint32_t device_entry_check(uint32_t index) { return call::maple_device_entry_byte13_set.tail(index); }
uint32_t device_entry_word32_equals(uint32_t index, uint32_t value) {
    return call::maple_device_entry_word32_equals.tail(index, value);
}
int32_t vibration_unit_present(uint32_t unit) { return call::vibration_unit_present.tail(unit); }

uint32_t yield() { return call::task_yield.tail(); }
void global_task_manager_tick() { call::task_manager_tick_thunk.tail(); }

void clear_all_sprite_layer_flags() { call::sprite_layer_clear_flags_all.tail(); }

uint32_t gd_fs_init(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node) {
    return call::gd_dev_select_default_and_call_0c.tail(maxOpenFiles, block, nodeValue, node);
}
// Changes to the directory at `path`, looked up from the current one (directory table 0).
uint32_t gd_change_directory(uint32_t path) { return call::gd_dev_call_20.tail(path, 0u); }

// pvr_set_reg_0x74_sign returns 0.
uint32_t pvr_set_reg_0x74_sign(uint32_t value) {
    return static_cast<uint32_t>(call::pvr_set_reg_0x74_sign.tail(value));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C022A12, vmu_slot_responds_thunk, game::engine::slot_responds)
VS2_GAME_FUNCTION(0x0C0313CE, maple_device_entry_byte12_get_thunk, game::engine::device_entry_byte12)
VS2_GAME_FUNCTION(0x0C03F322, task_yield_thunk, game::engine::yield)
VS2_GAME_FUNCTION(0x0C024120, vibration_unit_present_stub, game::engine::vibration_unit_present)
VS2_GAME_FUNCTION(0x0C0328AA, task_global_manager_tick_thunk, game::engine::global_task_manager_tick)
VS2_GAME_FUNCTION(0x0C022ABC, vmu_slot_check_ready_thunk, game::engine::slot_check_ready)
VS2_GAME_FUNCTION(0x0C03111E, maple_device_entry_word32_equals_thunk, game::engine::device_entry_word32_equals)
VS2_GAME_FUNCTION(0x0C0E9070, sprite_layer_clear_flags_all_thunk, game::engine::clear_all_sprite_layer_flags)
VS2_GAME_FUNCTION(0x0C020786, gd_fs_init_thunk, game::engine::gd_fs_init)
VS2_GAME_FUNCTION(0x0C0229FA, vmu_slot_hook_set_all_thunk, game::engine::slot_hook_set_all)
VS2_GAME_FUNCTION(0x0C0313D4, maple_device_entry_check_thunk, game::engine::device_entry_check)
VS2_GAME_FUNCTION(0x0C021538, gd_dev_call_20_arg2_zero_thunk, game::engine::gd_change_directory)
VS2_GAME_FUNCTION(0x0C022A00, vmu_slot_second_hook_set_all_thunk, game::engine::slot_second_hook_set_all)
VS2_GAME_FUNCTION(0x0C02BD70, pvr_set_reg_0x74_sign_thunk, game::engine::pvr_set_reg_0x74_sign)
