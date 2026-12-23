// Two more PVR register writers whose values are words passed by value on the stack (see
// stack_argument_setters.cpp for their siblings 0C04AD6E and 0C04AF56).
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {

// gfx_pvr_write_pair_regs: writes PVR register 0xBC with `first` and 0xC0 with `second`. Returns 0.
int32_t pvr_write_stacked_pair(StackWord first, StackWord second) {
    constexpr uint32_t kFirst = 0xBC, kSecond = 0xC0;
    call::pvr_write_reg(kFirst, first.value);
    call::pvr_write_reg(kSecond, second.value);
    return 0;
}

// gfx_pvr_write_reg_const: writes PVR register 0xB4 with `value`. Returns 0.
int32_t pvr_write_stacked_b4(StackWord value) {
    constexpr uint32_t kRegister = 0xB4;
    call::pvr_write_reg(kRegister, value.value);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04AD56, pvr_set_regs_bc_c0_stacked, game::gfx::pvr_write_stacked_pair)
VS2_GAME_FUNCTION(0x0C04ADC0, pvr_set_reg_0xb4, game::gfx::pvr_write_stacked_b4)
