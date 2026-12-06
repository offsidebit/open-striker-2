// The start of the options rows drawing (hud_options_rows_draw, 0C10E144): it opens the 76-byte frame the whole
// row loop runs in and jumps, with that frame still open, into the loop test (hud_draw_pad_status_thunk,
// pad_status_loop_tail.cpp), which runs the row body and in the end releases the frame and returns from here. Bound at
// register level: the frame, the saved pr and the registers at the jump are the loop's.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// hud_options_rows_draw (r4 = argument kept at frame +72, r14 = context): the page byte at frame +30 is the menu
// record's (context +52) s16 at +8 when it is 6, else that value mod 7 (math_mod_int, a register-protocol helper:
// r1 mod r0); the float at frame +60 is 80.0; the row counter (r3) starts at 0.
ExitsThroughPc options_rows_draw(Sh4Ctx& cpu) {
    constexpr uint32_t kMathModInt = 0x0C122400;   // r0 = r1 mod r0
    constexpr uint32_t kLoopTest = 0x0C10F58E;     // hud_draw_pad_status_thunk
    constexpr uint32_t kFrameBytes = 76;
    constexpr uint32_t kArgument = 72, kPage = 30, kFloat60 = 60;
    constexpr int16_t kLastPage = 6;
    constexpr uint32_t kPages = 7;
    constexpr uint32_t kEightyLiteral = 0x0C10E1B8;   // float 80.0 in the literal pool
    uint32_t* const r = cpu.r;
    r[15] -= 4;
    store<uint32_t>(r[15], cpu.pr);
    r[15] -= kFrameBytes;
    r[3] = r[15] + kArgument;
    store<uint32_t>(r[3], r[4]);
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(load<uint32_t>(r[14] + 52) + 8)));
    cpu.t = r[0] == static_cast<uint32_t>(kLastPage);
    if (cpu.t) {
        r[0] = kPage;
        r[2] = static_cast<uint32_t>(kLastPage);
        store<uint8_t>(r[15] + r[0], static_cast<uint8_t>(r[2]));
    } else {
        r[1] = load<uint32_t>(r[14] + 52);
        r[3] = kMathModInt;
        r[0] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(r[1] + 8)));
        r[1] = r[0];
        r[0] = kPages;
        jump_to_subroutine(kMathModInt, 0x0C10E16A);
        r[1] = r[15] + kPage;
        store<uint8_t>(r[1], static_cast<uint8_t>(r[0]));
    }
    r[0] = kEightyLiteral;   // mova
    r[2] = kLoopTest;
    cpu.fr.u[3] = load<uint32_t>(r[0]);
    r[0] = kFloat60;
    store<uint32_t>(r[15] + r[0], cpu.fr.u[3]);
    r[3] = 0;
    jump_game(kLoopTest);
    return {};
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10E144, hud_options_rows_draw, game::hud::options_rows_draw)
