// Jump stubs: one-instruction thunks of the original that forward the four argument registers to another function.
#include <cstdint>
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Forwards the four argument registers unchanged; the stub the original jumps
// out of never touches the stack, so the target sees the caller's frame.
uint32_t forward(uint32_t target, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return call_game<uint32_t>(target, a, b, c, d);
}

}  // namespace

// --- jump stubs ---
uint32_t jump_to_0c033222(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C033222, a, b, c, d); }
uint32_t jump_to_0c03d8f4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D8F4, a, b, c, d); }
uint32_t jump_to_task_yield(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C043A28, a, b, c, d); }
uint32_t jump_to_0c036f2c(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C036F2C, a, b, c, d); }
uint32_t jump_to_0c03f312(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03F312, a, b, c, d); }
uint32_t jump_to_0c03551a(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03551A, a, b, c, d); }
uint32_t jump_to_0c03d8d0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D8D0, a, b, c, d); }
uint32_t jump_to_0c122cc0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C122CC0, a, b, c, d); }
uint32_t jump_to_0c021d74(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C021D74, a, b, c, d); }
uint32_t jump_to_0c032bf0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C032BF0, a, b, c, d); }
uint32_t jump_to_0c03d904(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D904, a, b, c, d); }

// pvr_set_reg_0x74_sign_thunk: a tail jump to pvr_set_reg_0x74_sign(value), which returns 0.
uint32_t jump_to_pvr_set_reg_0x74_sign(uint32_t value) { return static_cast<uint32_t>(call::pvr_set_reg_0x74_sign.tail(value)); }

// Same, but the second argument is replaced by 0 before jumping.
uint32_t jump_to_0c021dda_with_zero(uint32_t a, uint32_t, uint32_t c, uint32_t d) {
    return forward(0x0C021DDA, a, 0, c, d);
}

// vmu_slot_second_hook_set_all_thunk: a tail jump to vmu_slot_second_hook_set_all(callback); r4 is the caller's.
uint32_t jump_to_vmu_slot_second_hook_set_all() { return tail_call_game<uint32_t>(0x0C032C08); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C022A12, vmu_slot_responds_thunk, game::engine::jump_to_0c033222)
VS2_GAME_FUNCTION(0x0C0313CE, maple_device_entry_byte12_get_thunk, game::engine::jump_to_0c03d8f4)
VS2_GAME_FUNCTION(0x0C03F322, task_yield_thunk, game::engine::jump_to_task_yield)
VS2_GAME_FUNCTION(0x0C024120, vibration_unit_present_stub, game::engine::jump_to_0c036f2c)
VS2_GAME_FUNCTION(0x0C0328AA, task_global_manager_tick_thunk, game::engine::jump_to_0c03f312)
VS2_GAME_FUNCTION(0x0C022ABC, vmu_slot_check_ready_thunk, game::engine::jump_to_0c03551a)
VS2_GAME_FUNCTION(0x0C03111E, maple_device_entry_word32_equals_thunk, game::engine::jump_to_0c03d8d0)
VS2_GAME_FUNCTION(0x0C0E9070, sprite_layer_clear_flags_all_thunk, game::engine::jump_to_0c122cc0)
VS2_GAME_FUNCTION(0x0C020786, gd_fs_init_thunk, game::engine::jump_to_0c021d74)
VS2_GAME_FUNCTION(0x0C0229FA, vmu_slot_hook_set_all_thunk, game::engine::jump_to_0c032bf0)
VS2_GAME_FUNCTION(0x0C0313D4, maple_device_entry_check_thunk, game::engine::jump_to_0c03d904)
VS2_GAME_FUNCTION(0x0C021538, gd_dev_call_20_arg2_zero_thunk, game::engine::jump_to_0c021dda_with_zero)
VS2_GAME_FUNCTION(0x0C022A00, vmu_slot_second_hook_set_all_thunk, game::engine::jump_to_vmu_slot_second_hook_set_all)
VS2_GAME_FUNCTION(0x0C02BD70, pvr_set_reg_0x74_sign_thunk, game::engine::jump_to_pvr_set_reg_0x74_sign)
