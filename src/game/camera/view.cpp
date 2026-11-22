// Building the view matrix: the graphics library's current matrix (XMTRX) is
// rotated and translated by game functions; these routines decide by what.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kRotateRoll = 0x0C029C10;          // sub_0c029c10(angle): rotation by a 16-bit angle
constexpr uint32_t kInverseSqrt = 0x0C027360;         // math_inv_sqrt(x): 1 / sqrt(x), guarded at zero
constexpr uint32_t kRotateElevation = 0x0C0299D0;     // gfx_mtx_rotate_x_sincos(sine, cosine)
constexpr uint32_t kRotateHeading = 0x0C029B80;       // gfx_mtx_rotate_y_sincos(sine, cosine)
constexpr uint32_t kTranslateNegative = 0x0C029F40;   // gfx_mtx_translate_neg(point)
constexpr uint32_t kStoreMatrix = 0x0C028900;         // gfx_mtx_store_regs(out): current matrix to out (0: the top)
constexpr uint32_t kLoadMatrix = 0x0C029060;          // sub_0c029060(in): 16 floats at in (0: the top) made current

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
    if (roll != 0) call_game(kRotateRoll, roll);

    const float dx = load<float>(target) - load<float>(eye);
    const float dy = load<float>(target + 4) - load<float>(eye + 4);
    const float dz = load<float>(target + 8) - load<float>(eye + 8);
    // Both sums as the original's fmac: the new square added to the rounded rest.
    const float squaredZ = dz * dz;
    const float horizontal = dx * dx + squaredZ;
    const float inverseHorizontal = call_game<float>(kInverseSqrt, horizontal);
    const float full = dy * dy + horizontal;
    const float inverseFull = call_game<float>(kInverseSqrt, full);

    call_game(kRotateElevation, -(dy * inverseFull), inverseFull / inverseHorizontal);
    call_game(kRotateHeading, dx * inverseHorizontal, -(dz * inverseHorizontal));
    call_game(kTranslateNegative, eye);
}

// Switches the graphics library to another matrix stack: the current matrix is stored at the live stack's top, the
// live header is saved into its slot, the header of `stack` becomes live and the matrix at its top current.
void select_matrix_stack(uint32_t stack) {
    uint32_t top;
    {
        // A saved register, the return address and the argument.
        GuestFrame frame(12);
        call_game(kStoreMatrix, 0u);
        copy_struct_words(stack_header(load<int8_t>(kActiveStack)), kStackHeaders, kHeaderSize);
        store<int8_t>(kActiveStack, static_cast<int8_t>(stack));
        copy_struct_words(kStackHeaders, stack_header(load<int8_t>(kActiveStack)), kHeaderSize);
        top = load<uint32_t>(kStackHeaders + kHeaderTop);
    }
    tail_call_game(kLoadMatrix, top);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C028E10, camera_look_at, game::camera::look_at)
VS2_GAME_FUNCTION(0x0C029370, camera_select_matrix_stack, game::camera::select_matrix_stack)
