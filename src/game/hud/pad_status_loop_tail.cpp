// The loop test of the options rows drawing (hud_options_rows_draw, 0C10E144): a piece of that function's body,
// entered by a jump with its 76-byte frame still open and the next row in r3. The native drawer
// (options_rows_entry.cpp) runs the test and the rows left, then releases the frame and returns from the parent.
#include "abi.h"
#include "hud/options_rows.h"

VS2_GAME_FUNCTION(0x0C10F58E, hud_draw_pad_status_thunk, game::hud::options_rows_resume_at_test)
