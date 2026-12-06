// longjmp of the Hitachi C library, the counterpart of c_setjmp (libc/setjmp.cpp).
//
// Its only references are the literal pools of task_sleep (0C0439EA) and task_manager_tick (0C043A2C), which
// src/port/tasks.cpp replaces with host coroutines, so nothing reaches it while those stand in. It is rewritten
// register-level: it restores the whole register file from a jmp_buf, and its "return" goes to the saved pr.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kReturnValue = 0x0C1C1EA4;   // word: the value longjmp makes setjmp return

// The jmp_buf layout (see setjmp.cpp): r15 at +0, r14 at +4, pr at +8, r13 down to r0 from +12, mach +68, macl +72,
// gbr +76, fr0..fr15 from +80, fpul +144, fpscr +148.
constexpr uint32_t kFloatRegisters = 80;
constexpr uint32_t kFloatTail = 88;   // from the last float register's address back to the r3 slot (+52)
constexpr uint32_t kIntegerTail = 52; // from the r3 slot back to the buffer

}  // namespace

// c_longjmp(buffer r4, value r5): stores the value in 0C1C1EA4, reloads fr0..fr15, fpul and fpscr, then gbr, macl,
// mach, r1..r14, r4, r15 and pr from the buffer, and returns (to the saved pr) with r0 = the value, or 1 when it is
// 0 (T = value == 0). The original walks the buffer with post-incremented float loads: with FPSCR.SZ set each of
// them is a pair move of 8 bytes (the last one without the increment), so every later offset moves with it; that
// form is kept.
void restore_context(Sh4Ctx& cpu) {
    store<uint32_t>(kReturnValue, cpu.r[5]);
    const bool pairs = (cpu.fpscr & FPSCR_SZ) != 0;
    uint32_t cursor = cpu.r[4] + kFloatRegisters;
    for (int reg = 0; reg < 16; ++reg) {
        if (pairs) {
            uint32_t* pair = dpair(&cpu, reg);
            pair[0] = load<uint32_t>(cursor);
            pair[1] = load<uint32_t>(cursor + 4);
        } else {
            cpu.fr.u[reg] = load<uint32_t>(cursor);
        }
        if (reg < 15) cursor += pairs ? 8 : 4;
    }
    cpu.fpul = load<uint32_t>(cursor + 4);
    set_fpscr(&cpu, load<uint32_t>(cursor + 8));
    const uint32_t integers = cursor - kFloatTail;
    cpu.gbr = load<uint32_t>(integers + 24);
    cpu.macl = load<uint32_t>(integers + 20);
    cpu.mach = load<uint32_t>(integers + 16);
    cpu.r[1] = load<uint32_t>(integers + 8);
    cpu.r[2] = load<uint32_t>(integers + 4);
    cpu.r[3] = load<uint32_t>(integers);
    const uint32_t buffer = integers - kIntegerTail;
    for (int reg = 5; reg <= 13; ++reg) cpu.r[reg] = load<uint32_t>(buffer + 44 - 4 * (reg - 5));
    cpu.r[14] = load<uint32_t>(buffer + 4);
    cpu.r[4] = load<uint32_t>(buffer + 48);
    cpu.r[15] = load<uint32_t>(buffer);
    cpu.pr = load<uint32_t>(buffer + 8);
    const uint32_t value = load<uint32_t>(kReturnValue);
    cpu.t = value == 0;
    cpu.r[0] = cpu.t ? 1 : value;
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C044700, c_longjmp, game::libc::restore_context)
