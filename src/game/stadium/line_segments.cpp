// The stadium's line list: the pitch markings drawn as screen-space line pieces.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::stadium {

// stadium_draw_line_segments @0C0F9E36: loads the current view matrix block into XMTRX, sets the line width to 2.0
// and the piece length to 64.0, then draws the line list 0C199F78 (a tail call).
void draw_line_segments() {
    constexpr uint32_t kLineList = 0x0C199F78;
    constexpr float kLineWidth = 2.0f, kSegmentLength = 64.0f;
    gfx::vector_unit::require_single_moves("stadium_draw_line_segments with FPSCR.SZ=1");
    {
        GuestFrame frame(4);   // pr
        gfx::vector_unit::load_matrix(call::gfx_get_matrix_block());
        call::gfx_set_line_width(kLineWidth);
        call::gfx_set_line_segment_length(kSegmentLength);
    }
    call::gfx_draw_line_list_mod.tail(kLineList);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F9E36, stadium_draw_line_segments, game::stadium::draw_line_segments)
