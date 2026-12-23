// Idle waits.
//
// After submitting a frame the engine waits for the PowerVR "render done"
// interrupt in a polling loop (0C04BBE0, part of the frame flip):
//
//     while (render_pending) wait_callback(arg);      // default callback: empty
//
// On the Dreamcast the CPU simply spins there. Our clock is the number of
// executed instructions, so spinning means executing millions of empty calls
// per frame just to let time pass. The native callback instead jumps the clock
// to the next moment the hardware can change state (next scanline or the
// scheduled render-done event); the interrupt is then delivered at the loop's
// next safe point exactly as before, at a fraction of the host CPU cost.
#include "rc_runtime.h"

namespace vs2 {

void pvr_wait_callback(Sh4Ctx* c) {
    // Only the two polls in the flip wait idle (return addresses after their
    // jsr); any other use of the empty callback stays a no-op.
    if (c == &g_cpu && (c->pr == 0x0C04BD40 || c->pr == 0x0C04BD80)) hw_idle(true);
    RC_CHECK(c, 0x0C04A0B0);   // the original is an empty function: its entry safe point, then its return
    c->pc = c->pr;
}
VS2_NATIVE_ENTRY(0x0C04A0B0, pvr_wait_callback)

}  // namespace vs2
