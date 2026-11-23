// Native replacement for the game's AICA sound driver (SNDDRV.BIN, "AM2/AICAsoundDrv991008/Ver1.76vs"): the game's
// ARM7 program is never run. aica.cpp calls these from its per-sample loop. See docs/10-sound-driver.md for the driver
// being reproduced. VS2_SND_PASS / VS2_SND_BOOT tune its pass rate and boot delay (diagnostics).
#pragma once
#include <cstdint>

namespace vs2::snd {

// The SH-4 released the sound CPU from reset (ARMRST bit 0 cleared): start the driver from its reset vector.
void start();
// The SH-4 put the sound CPU back into reset: the driver stops where it is.
void stop();
// One sample period has elapsed (after the AICA timers advanced): runs the interrupt handler when an enabled
// interrupt is pending, and the main loop at its pass rate.
void step();

}  // namespace vs2::snd
