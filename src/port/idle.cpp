// Idle waits.
//
// After submitting a frame the engine waits for the PowerVR "render done"
// interrupt in a polling loop (0C04BBE0, part of the frame flip):
//
//     while (render_pending) wait_callback(arg);      // default callback: empty
//
// On the Dreamcast the CPU simply spins there. Here time passes only
// where the game waits: the native callback moves the clock to the next moment
// the hardware can change state (next scanline or the scheduled render-done
// event) and takes the interrupt that became due.
#include "rc_runtime.h"

namespace vs2 {

void pvr_wait_callback(Sh4Ctx* c) {
    // Only the two polls in the flip wait idle (return addresses after their
    // jsr); any other use of the empty callback stays a no-op.
    if (c == &g_cpu && (c->pr == 0x0C04BD40 || c->pr == 0x0C04BD80)) hw_idle(true);
    RC_CHECK(c, 0x0C04A0B0);   // takes the interrupt that became due
    c->pc = c->pr;
}
VS2_NATIVE_ENTRY(0x0C04A0B0, pvr_wait_callback)

}  // namespace vs2
