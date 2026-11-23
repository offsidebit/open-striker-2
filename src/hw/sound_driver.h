// Native replacement for the game's AICA sound driver (SNDDRV.BIN, "AM2/AICAsoundDrv991008/Ver1.76vs").
// Selected with VS2_NATIVE_SOUND=1; the ARM7 core and its recompiled blocks then never run. aica.cpp calls these
// from its per-sample loop in place of arm_run. See work/arm/ANALYSIS.md for the driver being reproduced.
#pragma once
#include <cstdint>

namespace vs2::snd {

bool native_enabled();   // VS2_NATIVE_SOUND=1, read once

// The SH-4 released the ARM7 from reset (ARMRST bit 0 cleared): start the driver from its reset vector.
void start();
// The SH-4 put the ARM7 back into reset: the driver stops where it is.
void stop();
// One sample period has elapsed (after the AICA timers advanced): runs the interrupt handler when an enabled
// interrupt is pending, and the main loop at its pass rate.
void step();

// Shadow oracle, VS2_NATIVE_SOUND=shadow: the ARM7 driver runs the game as usual and the native driver runs in
// lockstep on private copies of sound RAM and of the AICA registers, one main-loop pass after each of the ARM's
// passes, with the ARM's timer interrupts replayed at the point of the pass where they landed. Its register writes
// go to the VS2_AICA_TRACE log as writer N (tools/aica_trace_diff.py --pair compares them with the ARM's, writer A),
// and its sound RAM is compared with the ARM's after every pass that did work (first differences logged as [shadow]).
bool shadow_enabled();
void shadow_reset();                          // the ARM7 starts from its reset vector (sound RAM is copied)
void shadow_sh4_write(uint32_t off, int size, uint32_t armPc);   // the SH-4 wrote sound RAM (mirrored into the copy)
// The ARM is about to run the block at pc; interruptedPc / interruptedR8: where its last interrupt landed.
void shadow_arm_block(uint32_t pc, uint32_t interruptedPc, uint32_t interruptedR8);
// The ARM read a voice's SGC/EG (0x2810) or play position (0x2814): the shadow's monitor gets the same values in
// the same order (both drivers look at the same voice in the same pass while they agree).
void shadow_arm_readback(uint32_t off, uint32_t ch, uint32_t value);
void shadow_shutdown();

}  // namespace vs2::snd
