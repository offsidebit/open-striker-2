// The background plane: the polygon the ISP draws behind everything (placed into each list by
// ta_place_background_polygon, pvr_frame_events.cpp).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Builds the background polygon at 0C23A700 from the three vertex records whose pointers are at `vertices`: the
// three header words of the current polygon state (0C23A7FC..0C23A804), then x, y, z and colour (+4, +8, +12,
// +24) of each vertex; stores its length in bytes (0C23A7F8), sets the ISP flags for the polygon type of the
// header and keeps the first vertex's depth as the ISP_BACKGND_D shadow (0C23A80C). Returns 0.
int32_t ta_set_background_polygon(uint32_t vertices) {
    constexpr uint32_t kHeaderWords = 0x0C23A7FC, kPolygon = 0x0C23A700, kPolygonBytes = 0x0C23A7F8;
    constexpr uint32_t kBackgroundDepth = 0x0C23A80C;
    constexpr uint32_t kVertexFields[] = {4, 8, 12, 24};   // x, y, z, colour
    constexpr uint32_t kVertexCount = 3, kVertexZ = 12;
    constexpr uint32_t kClassify = 0x0C05268A;   // ta_classify_polygon_type(isp word) -> type
    constexpr uint32_t kSetIspFlags = 0x0C052660; // ta_set_isp_flags(type, a, b)
    constexpr uint32_t kFrameBytes = 28;          // two saved registers, pr, a header word and the vertex pointers
    GuestFrame frame(kFrameBytes);
    const uint32_t header_middle = frame[0], vertex_pointers = frame[4];
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        store<uint32_t>(vertex_pointers + 4 * i, load<uint32_t>(vertices + 4 * i));
    }
    const uint32_t isp_word = load<uint32_t>(kHeaderWords);
    store<uint32_t>(header_middle, load<uint32_t>(kHeaderWords + 4));
    const uint32_t header_last = load<uint32_t>(kHeaderWords + 8);

    uint32_t word = 0;
    const auto emit = [&word](uint32_t value) { store<uint32_t>(kPolygon + 4 * word++, value); };
    emit(isp_word);
    emit(load<uint32_t>(header_middle));
    emit(header_last);
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        for (uint32_t field : kVertexFields) emit(load<uint32_t>(load<uint32_t>(vertex_pointers + 4 * i) + field));
    }
    store<uint32_t>(kPolygonBytes, word * 4);
    call_game(kSetIspFlags, call_game<uint32_t>(kClassify, isp_word), 0u, 0u);
    store<uint32_t>(kBackgroundDepth, load<uint32_t>(load<uint32_t>(vertex_pointers) + kVertexZ));
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C052800, ta_set_background_polygon, game::gfx::ta_set_background_polygon)
