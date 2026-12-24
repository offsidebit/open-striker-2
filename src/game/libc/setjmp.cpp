// setjmp of the Hitachi C library, used by the cooperative task manager to give each task its own register context.
#include "abi.h"

namespace vs2::game::libc {
namespace {

// The jmp_buf layout: integer registers first, then the FPU registers.
enum JumpBufferOffset : uint32_t {
    kStackPointer = 0,        // r15
    kFramePointer = 4,        // r14
    kReturnAddress = 8,       // pr
    kSavedRegisters = 12,     // r13 down to r0, one word each
    kMultiplyHigh = 68,       // mach
    kMultiplyLow = 72,        // macl
    kGlobalBase = 76,         // gbr
    kFloatRegisters = 80,     // fr0..fr15
    kFloatCommunication = 144,  // fpul
    kFloatStatus = 148,       // fpscr
};

// c_setjmp: saves the caller's registers into the buffer at r4 and returns 0. The original stores them in this order
// (r14 goes through the buffer: it briefly holds pr), and leaves r4 = the buffer word at +48 (r4 itself) and r14
// reloaded from +4. With FPSCR.SZ set its float stores would be pair moves; that form is left to the original.
void save_context(Sh4Ctx& cpu) {
    if (cpu.fpscr & FPSCR_SZ) {
        run_original(&cpu, 0x0C044774);
        return;
    }
    const uint32_t buffer = cpu.r[4];
    store<uint32_t>(buffer + kStackPointer, cpu.r[15]);
    store<uint32_t>(buffer + kFramePointer, cpu.r[14]);
    store<uint32_t>(buffer + kReturnAddress, cpu.pr);
    cpu.r[14] = load<uint32_t>(buffer + kFramePointer);
    for (int reg = 13; reg >= 0; --reg) store<uint32_t>(buffer + kSavedRegisters + 4 * (13 - reg), cpu.r[reg]);
    store<uint32_t>(buffer + kMultiplyHigh, cpu.mach);
    store<uint32_t>(buffer + kMultiplyLow, cpu.macl);
    store<uint32_t>(buffer + kGlobalBase, cpu.gbr);
    store<uint32_t>(buffer + kFloatStatus, cpu.fpscr);
    store<uint32_t>(buffer + kFloatCommunication, cpu.fpul);
    for (int reg = 15; reg >= 0; --reg) store<uint32_t>(buffer + kFloatRegisters + 4 * reg, cpu.fr.u[reg]);
    // The callers are C++ and hold their values elsewhere: what these registers have is of no meaning.
    undefined_value(buffer + kFramePointer, 4);
    undefined_value(buffer + kSavedRegisters, 4 * 14);
    cpu.r[4] = load<uint32_t>(buffer + kSavedRegisters + 4 * (13 - 4));
    cpu.r[0] = 0;
}

}  // namespace
}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C044774, c_setjmp, game::libc::save_context)
