// Register-level helpers for the libshinobi model sub-drawer stages (shinobi_*.cpp): the hand-written routines
// switch to 64-bit float moves with `fschg` and move register pairs to and from memory, mostly through the store
// queues. These do exactly what the emulated instructions do (src/cpu/sh4ctx.h, dpair): with FPSCR.SZ = 1 an even
// register number moves the pair frN/frN+1 of the front bank, an odd one the back-bank pair XD (xf[N-1], xf[N]).
//
// Every stage is entered with FPSCR.SZ = 0 (the callers never leave pair moves on across a call); they check it,
// because with SZ = 1 their single moves would be pair moves and their `fschg` would turn pair moves off.
#pragma once
#include <cstdint>

#include "guest.h"
#include "rc_runtime.h"

namespace vs2::game::sdk::shinobi {

inline void require_single_moves(Sh4Ctx& cpu, const char* what) {
    if (cpu.fpscr & FPSCR_SZ) sh4_fatal(what, cpu.pr);
}

// fschg
inline void toggle_pair_moves(Sh4Ctx& cpu) { cpu.fpscr ^= FPSCR_SZ; }

// fmov.s @address,DRn / XDn (SZ = 1).
inline void load_pair(Sh4Ctx& cpu, int n, uint32_t address) {
    uint32_t* const p = dpair(&cpu, n);
    p[0] = R32(address);
    p[1] = R32(address + 4);
}
// fmov.s DRn / XDn,@address (SZ = 1).
inline void store_pair(Sh4Ctx& cpu, int n, uint32_t address) {
    const uint32_t* const p = dpair(&cpu, n);
    W32(address, p[0]);
    W32(address + 4, p[1]);
}
// fmov.s DRn,@-rM (SZ = 1).
inline void push_pair(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    pointer -= 8;
    store_pair(cpu, n, pointer);
}
// fmov.s @rM+,DRn (SZ = 1).
inline void pop_pair(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    load_pair(cpu, n, pointer);
    pointer += 8;
}
// fmov DRm,DRn (SZ = 1): the source pair is read whole before the destination is written.
inline void move_pair(Sh4Ctx& cpu, int from, int to) {
    const uint32_t* const s = dpair(&cpu, from);
    const uint32_t a = s[0], b = s[1];
    uint32_t* const t = dpair(&cpu, to);
    t[0] = a;
    t[1] = b;
}

// fmov.s FRn,@-rM / fmov.s @rM+,FRn (SZ = 0).
inline void push_single(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    pointer -= 4;
    W32(pointer, cpu.fr.u[n]);
}
inline void pop_single(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    cpu.fr.u[n] = R32(pointer);
    pointer += 4;
}

// mov.l rN,@-rM / mov.l @rM+,rN
inline void push_word(uint32_t value, uint32_t& pointer) {
    pointer -= 4;
    W32(pointer, value);
}
inline uint32_t pop_word(uint32_t& pointer) {
    const uint32_t value = R32(pointer);
    pointer += 4;
    return value;
}

constexpr uint32_t kZeroBits = 0x00000000, kOneBits = 0x3F800000;   // fldi0 / fldi1

}  // namespace vs2::game::sdk::shinobi
