// Building the view matrix: the graphics library's current matrix (XMTRX) is
// rotated and translated by game functions; these routines decide by what.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/functions.h"

namespace vs2::game::camera {
namespace {

// The graphics library keeps several matrix stacks. The live one is described by the 12-byte header at 0C1AD308
// (depth, capacity, base, top - gfx/matrix.h); the headers of all of them are kept in 12-byte slots from that same
// address, so slot 0 is the live header itself. The byte at 0C1AD304 says which slot is live.
constexpr uint32_t kActiveStack = 0x0C1AD304;         // s8: slot of the live stack
constexpr uint32_t kStackHeaders = 0x0C1AD308;        // the live header, and slot 0 of the saved ones
constexpr uint32_t kHeaderSize = 12;
constexpr uint32_t kHeaderTop = 8;                    // u32: where the stack's next push stores

uint32_t stack_header(int8_t slot) { return kStackHeaders + kHeaderSize * static_cast<uint32_t>(slot); }

}  // namespace

// camera_look_at: turns the current matrix to look from `eye` at `target`
// (two float triples): first the roll (a 16-bit angle; 0 skips it), then the
// elevation and the heading of the direction, each given as a sine/cosine
// pair built from inverse square roots of the horizontal and full squared
// lengths, then the translation by -eye.
void look_at(uint32_t eye, uint32_t target, uint32_t rollArgument) {
    const uint32_t roll = rollArgument & 0xFFFF;
    // Three saved registers, fr13..fr15, pr and the direction (a local triple).
    GuestFrame frame(40);
    if (roll != 0) call::gfx_mtx_rotate_z_u16_angle(roll);

    const float dx = load<float>(target) - load<float>(eye);
    const float dy = load<float>(target + 4) - load<float>(eye + 4);
    const float dz = load<float>(target + 8) - load<float>(eye + 8);
    // Both sums as the original's fmac: the new square added to the rounded rest.
    const float squaredZ = dz * dz;
    const float horizontal = dx * dx + squaredZ;
    const float inverseHorizontal = call::math_inv_sqrt(horizontal);
    const float full = dy * dy + horizontal;
    const float inverseFull = call::math_inv_sqrt(full);

    call::gfx_mtx_rotate_x_sincos(-(dy * inverseFull), inverseFull / inverseHorizontal);
    call::gfx_mtx_rotate_y_sincos(dx * inverseHorizontal, -(dz * inverseHorizontal));
    call::gfx_mtx_translate_neg(eye);
}

// Switches the graphics library to another matrix stack: the current matrix is stored at the live stack's top, the
// live header is saved into its slot, the header of `stack` becomes live and the matrix at its top current.
void select_matrix_stack(uint32_t stack) {
    uint32_t top;
    {
        // A saved register, the return address and the argument.
        GuestFrame frame(12);
        call::gfx_mtx_store_current(0u);
        copy_struct_words(stack_header(load<int8_t>(kActiveStack)), kStackHeaders, kHeaderSize);
        store<int8_t>(kActiveStack, static_cast<int8_t>(stack));
        copy_struct_words(kStackHeaders, stack_header(load<int8_t>(kActiveStack)), kHeaderSize);
        top = load<uint32_t>(kStackHeaders + kHeaderTop);
    }
    call::gfx_mtx_load_current.tail(top);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C028E10, camera_look_at, game::camera::look_at)
VS2_GAME_FUNCTION(0x0C029370, camera_select_matrix_stack, game::camera::select_matrix_stack)
