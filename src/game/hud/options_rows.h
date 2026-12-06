// The options rows drawer (options_rows_entry.cpp): the entries of its inner pieces, which the generated originals
// reach by jumps with the parent's 76-byte frame still open.
#pragma once

namespace vs2::game::hud {

// 0C10E17E (hud_draw_pad_status): draws the row at frame +48 and the rest, then returns from the parent.
void options_rows_resume_at_row();
// 0C10F58E (hud_draw_pad_status_thunk): the loop test for the row in r3, the rows left, then returns from the parent.
void options_rows_resume_at_test();

}  // namespace vs2::game::hud
