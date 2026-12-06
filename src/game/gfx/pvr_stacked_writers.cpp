// Two more PVR register writers that take their values on the stack (the words at the caller's stack pointer; see
// stack_argument_setters.cpp for their siblings 0C04AD6E and 0C04AF56).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;   // pvr_write_reg(offset, value)
constexpr uint32_t kSavedPr = 4;                     // the frame: the saved pr

}  // namespace

// gfx_pvr_write_pair_regs: writes PVR register 0xBC with the first stack argument and 0xC0 with the second (read
// after the first write, as the original does). Returns 0.
int32_t pvr_write_stacked_pair() {
    constexpr uint32_t kFirst = 0xBC, kSecond = 0xC0;
    GuestFrame frame(kSavedPr);
    call_game(kPvrWriteRegister, kFirst, load<uint32_t>(frame[kSavedPr]));
    call_game(kPvrWriteRegister, kSecond, load<uint32_t>(frame[kSavedPr + 4]));
    return 0;
}

// gfx_pvr_write_reg_const: writes PVR register 0xB4 with the stack argument. Returns 0.
int32_t pvr_write_stacked_b4() {
    constexpr uint32_t kRegister = 0xB4;
    const uint32_t value = stack_argument(0);
    GuestFrame frame(kSavedPr);
    call_game(kPvrWriteRegister, kRegister, value);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04AD56, pvr_set_regs_bc_c0_stacked, game::gfx::pvr_write_stacked_pair)
VS2_GAME_FUNCTION(0x0C04ADC0, pvr_set_reg_0xb4, game::gfx::pvr_write_stacked_b4)
