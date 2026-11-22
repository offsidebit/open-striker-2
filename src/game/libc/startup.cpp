// The C runtime's start-up code: clearing the zero-initialised data (BSS).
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
    const uint32_t first = load<uint32_t>(descriptor);
    const uint32_t words = load<uint32_t>(descriptor + 4);
    uint32_t address = first;
    for (uint32_t remaining = words;;) {
        store<uint32_t>(address, 0);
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

}  // namespace
}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C0200B4, crt_clear_bss_1, game::libc::clear_bss_1)
VS2_GAME_FUNCTION(0x0C0200CC, crt_clear_bss_2, game::libc::clear_bss_2)
VS2_GAME_FUNCTION(0x0C0200E4, crt_clear_bss_3, game::libc::clear_bss_3)
