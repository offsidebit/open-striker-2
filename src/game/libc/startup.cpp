// The C runtime's start-up code: game_entry, and clearing the zero-initialised data (BSS).
//
// The runtime keeps its three BSS areas as {first word, word count} pairs in a literal pool at 0C0200FC; each of the
// three routines clears one of them. They are called from the start-up assembly with their own register usage, so
// they are bound at register level (abi.h) and leave the registers as the originals do.
#include "abi.h"

namespace vs2::game::libc {
namespace {

constexpr uint32_t kBssDescriptors = 0x0C0200FC;
constexpr uint32_t kDescriptorBytes = 8;

// Zeroes one area word by word. Leaves r0 just past its descriptor, r2 past the area, r3 and r4 zero and T set (the
// count reached zero). The original's loop is a safe point on every back-edge; so is this one.
void clear_bss_area(Sh4Ctx& cpu, uint32_t descriptor, uint32_t loopHead) {
    const uint32_t first = bus::load<uint32_t>(descriptor);
    const uint32_t words = bus::load<uint32_t>(descriptor + 4);
    uint32_t address = first;
    for (uint32_t remaining = words;;) {
        bus::store<uint32_t>(address, 0);
        address += 4;
        if (--remaining == 0) break;
        loop_back_edge(loopHead);
    }
    cpu.r[0] = descriptor + kDescriptorBytes;
    cpu.r[2] = address;
    cpu.r[3] = 0;
    cpu.r[4] = 0;
    cpu.t = 1;
}

void clear_bss_1(Sh4Ctx& cpu) { clear_bss_area(cpu, kBssDescriptors + 0 * kDescriptorBytes, 0x0C0200BC); }
void clear_bss_2(Sh4Ctx& cpu) { clear_bss_area(cpu, kBssDescriptors + 1 * kDescriptorBytes, 0x0C0200D4); }
void clear_bss_3(Sh4Ctx& cpu) { clear_bss_area(cpu, kBssDescriptors + 2 * kDescriptorBytes, 0x0C0200EC); }

void fmov_from_fr0(Sh4Ctx& cpu, int reg) {  // fmov fr0,frN (a pair move when FPSCR.SZ is set)
    if (cpu.fpscr & FPSCR_SZ) {
        const uint32_t* source = dpair(&cpu, 0);
        uint32_t* target = dpair(&cpu, reg);
        const uint32_t a = source[0], b = source[1];
        target[0] = a;
        target[1] = b;
    } else {
        cpu.fr.u[reg] = cpu.fr.u[0];
    }
}

constexpr uint32_t kCacheControl = 0xFF00001C;   // CCR
constexpr uint32_t kCachesOn = 261;              // operand and instruction cache enabled, copy-back
constexpr uint32_t kStartWords = 0x0C0200AC;     // the initial stack pointer, then the main function

}  // namespace

// game_entry (0C020000, where the boot code starts the game): turns the caches on (from the uncached mirror), sets
// the stack, clears the BSS and calls the main function with every register zero. The main function never returns;
// the original would spin here if it did.
NeverReturns game_entry(Sh4Ctx& cpu) {
    cpu.r[1] = 0x1FFFFFFF;
    cpu.r[0] = 0xAC020010;  // jmp to the next instruction in the uncached mirror
    cpu.r[0] = kCacheControl;
    cpu.r[1] = kCachesOn;
    bus::store<uint32_t>(kCacheControl, kCachesOn);
    cpu.r[1] = 0x1FFFFFFF;
    cpu.r[0] = 0x0C020030;  // and back to the cached area
    cpu.r[0] = kStartWords;
    cpu.r[15] = bus::load<uint32_t>(kStartWords);
    cpu.r[0] = kStartWords + 4;
    jump_to_subroutine(0x0C0200B4, 0x0C020038);  // crt_clear_bss_1..3 (bsr)
    jump_to_subroutine(0x0C0200CC, 0x0C02003C);
    jump_to_subroutine(0x0C0200E4, 0x0C020040);
    cpu.r[0] = kStartWords;
    cpu.r[15] = bus::load<uint32_t>(kStartWords);
    cpu.r[0] = bus::load<uint32_t>(kStartWords + 4);
    for (int reg = 1; reg <= 14; ++reg) cpu.r[reg] = 0;
    cpu.fr.u[0] = 0;
    for (int reg = 1; reg <= 15; ++reg) fmov_from_fr0(cpu, reg);
    jump_to_subroutine(cpu.r[0], 0x0C0200A6);
    for (;;) loop_back_edge(0x0C0200A6);
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C020000, game_entry, game::libc::game_entry)
VS2_GAME_FUNCTION(0x0C0200B4, crt_clear_bss_1, game::libc::clear_bss_1)
VS2_GAME_FUNCTION(0x0C0200CC, crt_clear_bss_2, game::libc::clear_bss_2)
VS2_GAME_FUNCTION(0x0C0200E4, crt_clear_bss_3, game::libc::clear_bss_3)
