// Background-plane builders of the float-colour and intensity vertex types without texture (entries 1 and 2 of
// kmSetBackGroundPlane's table of one builder per vertex type at 0C18ADBC, see sdk/kamui_render.cpp). Same shape as
// ta_set_background_polygon (ta_background.cpp): the three header words of the current polygon state, then x, y, z
// and a packed colour word per vertex, the length, the ISP flags for the header's polygon type and the first
// vertex's depth as the ISP_BACKGND_D shadow.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kHeaderWords = 0x0C23A7FC;      // the three header words of the current polygon state
constexpr uint32_t kPolygon = 0x0C23A700;          // the background polygon block, one word per index
constexpr uint32_t kPolygonBytes = 0x0C23A7F8;
constexpr uint32_t kBackgroundDepth = 0x0C23A80C;  // ISP_BACKGND_D shadow: the first vertex's z
constexpr uint32_t kClassify = 0x0C05268A;         // ta_classify_polygon_type(isp word) -> type
constexpr uint32_t kSetIspFlags = 0x0C052660;      // ta_set_isp_flags(type, a, b)
constexpr uint32_t kX = 4, kY = 8, kZ = 12;
constexpr uint32_t kVertexCount = 3;
// The original's frame: r14, r13 and pr, then the header's middle word (@0) and the three vertex pointers (@4..@12).
constexpr uint32_t kFrameBytes = 28, kHeaderMiddle = 0, kPointers = 4;

constexpr float kByteScale = 255.0f;   // 0x437F0000

// A float (0..1) scaled to a byte, truncated as ftrc does.
uint32_t byte_of(uint32_t address) { return op_ftrc(load<float>(address) * kByteScale); }

// Float colour (A, R, G, B at +16..+28) as one ARGB word.
uint32_t packed_float_colour(uint32_t vertex) {
    return byte_of(vertex + 16) << 24 | byte_of(vertex + 20) << 16 | byte_of(vertex + 24) << 8 | byte_of(vertex + 28);
}

// Intensity (+24) replicated into all four bytes.
uint32_t replicated_intensity(uint32_t vertex) {
    const uint32_t level = byte_of(vertex + 24);
    return level << 24 | level << 16 | level << 8 | level;
}

int32_t build_polygon(uint32_t vertices, uint32_t (*colour)(uint32_t)) {
    GuestFrame frame(kFrameBytes);
    const uint32_t header_middle = frame[kHeaderMiddle], vertex_pointers = frame[kPointers];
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
        const uint32_t slot = vertex_pointers + 4 * i;
        for (uint32_t field : {kX, kY, kZ}) emit(load<uint32_t>(load<uint32_t>(slot) + field));
        emit(colour(load<uint32_t>(slot)));
    }
    store<uint32_t>(kPolygonBytes, word << 2);
    call_game(kSetIspFlags, call_game<uint32_t>(kClassify, isp_word), 0u, 0u);
    store<uint32_t>(kBackgroundDepth, load<uint32_t>(load<uint32_t>(vertex_pointers) + kZ));
    return 0;
}

}  // namespace

// gfx_ta_emit_poly_f16_full_direct_l231 (vertex type 1): the colour from four floats. Returns 0.
int32_t ta_set_background_polygon_float_colour(uint32_t vertices) {
    return build_polygon(vertices, packed_float_colour);
}

// gfx_ta_emit_poly_f16_full_direct_l186 (vertex type 2): the colour from the intensity. Returns 0.
int32_t ta_set_background_polygon_intensity(uint32_t vertices) {
    return build_polygon(vertices, replicated_intensity);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C052904, ta_set_background_polygon_float_colour, game::gfx::ta_set_background_polygon_float_colour)
VS2_GAME_FUNCTION(0x0C052B00, ta_set_background_polygon_intensity, game::gfx::ta_set_background_polygon_intensity)
