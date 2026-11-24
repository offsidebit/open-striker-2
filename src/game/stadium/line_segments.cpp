// The stadium's line list: the pitch markings drawn as screen-space line pieces.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::stadium {

// stadium_draw_line_segments @0C0F9E36: loads the current view matrix block into XMTRX, sets the line width to 2.0
// and the piece length to 64.0, then draws the line list 0C199F78 (a tail call).
void draw_line_segments() {
    constexpr uint32_t kMatrixBlock = 0x0C11442C;       // gfx_get_matrix_block()
    constexpr uint32_t kSetLineWidth = 0x0C02D3F0;      // gfx_set_line_width(width)
    constexpr uint32_t kSetSegmentLength = 0x0C02D3E0;  // gfx_set_line_segment_length(length)
    constexpr uint32_t kDrawLineList = 0x0C02D3C0;      // gfx_draw_line_list_mod(list)
    constexpr uint32_t kLineList = 0x0C199F78;
    constexpr float kLineWidth = 2.0f, kSegmentLength = 64.0f;
    gfx::vector_unit::require_single_moves("stadium_draw_line_segments with FPSCR.SZ=1");
    {
        GuestFrame frame(4);   // pr
        gfx::vector_unit::load_matrix(call_game<uint32_t>(kMatrixBlock));
        call_game(kSetLineWidth, kLineWidth);
        call_game(kSetSegmentLength, kSegmentLength);
    }
    tail_call_game(kDrawLineList, kLineList);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F9E36, stadium_draw_line_segments, game::stadium::draw_line_segments)
