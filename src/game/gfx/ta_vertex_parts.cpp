// The optional parts of a background-plane vertex (ta_background_intensity.cpp and the other builders of the table at
// 0C18ADBC): each appends words to the background polygon block at 0C23A700 when the polygon's ISP/TSP header word
// asks for them, and returns the next word index.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPolygon = 0x0C23A700;   // the background polygon block, one word per index
constexpr uint32_t kOffsetBit = 0x01000000;   // header: the vertices carry an offset colour
constexpr uint32_t kTexturedBit = 0x02000000; // header: the vertices carry texture coordinates
constexpr uint32_t kUv16Bit = 0x00400000;     // header: 16-bit texture coordinates (one packed word)

uint32_t append(uint32_t index, uint32_t word) {
    store<uint32_t>(kPolygon + (index << 2), word);
    return index + 1;
}

}  // namespace

// gfx_ta_store_isp_flag_word: appends `offsetColour` when the header has the offset bit.
uint32_t ta_vertex_append_offset(uint32_t header, uint32_t index, uint32_t offsetColour) {
    if (header & kOffsetBit) index = append(index, offsetColour);
    return index;
}

// gfx_ta_store_isp_flag_pair: for a textured header appends the packed coordinates `uv` as they are (16-bit
// coordinates), or split into two words: its high half (u) and its low half moved up (v).
uint32_t ta_vertex_append_packed_uv(uint32_t header, uint32_t index, uint32_t uv) {
    if (header & kTexturedBit) {
        if (header & kUv16Bit) {
            index = append(index, uv);
        } else {
            index = append(index, uv & 0xFFFF0000u);
            index = append(index, (uv & 0xFFFF) << 16);
        }
    }
    return index;
}

// gfx_ta_store_isp_flag_masked: for a textured header appends the two coordinate words `u` and `v`.
uint32_t ta_vertex_append_uv(uint32_t header, uint32_t index, uint32_t u, uint32_t v) {
    if (header & kTexturedBit) {
        index = append(index, u);
        index = append(index, v);
    }
    return index;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0526A8, ta_vertex_append_offset, game::gfx::ta_vertex_append_offset)
VS2_GAME_FUNCTION(0x0C0526BC, ta_vertex_append_packed_uv, game::gfx::ta_vertex_append_packed_uv)
VS2_GAME_FUNCTION(0x0C0526F0, ta_vertex_append_uv, game::gfx::ta_vertex_append_uv)
