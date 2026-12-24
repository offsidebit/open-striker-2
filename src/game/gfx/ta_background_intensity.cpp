// Background-plane builders of the intensity vertex types (entries 13 and 14 of kmSetBackGroundPlane's table of one
// builder per vertex type at 0C18ADBC, see sdk/kamui_render.cpp), and the three entries after them, which reject
// their vertex types. The first builder of the table, ta_set_background_polygon, is in ta_background.cpp.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kHeaderWords = 0x0C23A7FC;      // the three header words of the current polygon state
constexpr uint32_t kPolygon = 0x0C23A700;          // the background polygon block, one word per index
constexpr uint32_t kPolygonBytes = 0x0C23A7F8;
constexpr uint32_t kBackgroundDepth = 0x0C23A80C;  // ISP_BACKGND_D shadow: the first vertex's z
// The three words after the header store the optional parts of a vertex and return the next word index.

// The vertex record.
constexpr uint32_t kX = 4, kY = 8, kZ = 12, kU = 16, kV = 20, kIntensity = 24, kOffsetIntensity = 28;
constexpr uint32_t kVertexCount = 3;

enum class UvForm { kTwoWords, kPacked };

// A float intensity (0..1) scaled to a byte, truncated as ftrc does, and replicated into all four bytes.
uint32_t replicated_intensity(uint32_t vertex, uint32_t field) {
    constexpr float kByteScale = 255.0f;  // 0x437F0000
    const uint32_t level = op_ftrc(load<float>(vertex + field) * kByteScale);
    return level << 24 | level << 16 | level << 8 | level;
}

// Shared body of both builders: the header words, then per vertex x, y, z, the UV words (when the header's
// textured bit is set), the intensity and the offset intensity (when the header's offset bit is set).
int32_t build_intensity_polygon(uint32_t vertices, UvForm uvForm) {
    const uint32_t isp_word = load<uint32_t>(kHeaderWords);
    const uint32_t header_middle = load<uint32_t>(kHeaderWords + 4);
    const uint32_t header_last = load<uint32_t>(kHeaderWords + 8);

    uint32_t word = 0;
    const auto emit = [&word](uint32_t value) { store<uint32_t>(kPolygon + 4 * word++, value); };
    emit(isp_word);
    emit(header_middle);
    emit(header_last);
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        const uint32_t vertex = load<uint32_t>(vertices + 4 * i);
        for (uint32_t field : {kX, kY, kZ}) emit(load<uint32_t>(vertex + field));
        if (uvForm == UvForm::kTwoWords) {
            const uint32_t u = load<uint32_t>(vertex + kU), v = load<uint32_t>(vertex + kV);
            word = call::ta_vertex_append_uv(isp_word, word, u, v);
        } else {
            word = call::ta_vertex_append_packed_uv(isp_word, word, load<uint32_t>(vertex + kU));
        }
        emit(replicated_intensity(vertex, kIntensity));
        const uint32_t offset = replicated_intensity(vertex, kOffsetIntensity);
        word = call::ta_vertex_append_offset(isp_word, word, offset);
    }
    store<uint32_t>(kPolygonBytes, word << 2);
    call::ta_set_isp_flags(static_cast<uint32_t>(call::ta_classify_polygon_type(isp_word)), 0u, 0u);
    store<uint32_t>(kBackgroundDepth, load<uint32_t>(load<uint32_t>(vertices) + kZ));
    return 0;
}

}  // namespace

// Builder for the intensity vertex type with two-word UVs. Returns 0.
int32_t ta_set_background_polygon_intensity_uv(uint32_t vertices) {
    return build_intensity_polygon(vertices, UvForm::kTwoWords);
}

// Builder for the intensity vertex type with a packed (16-bit) UV word. Returns 0.
int32_t ta_set_background_polygon_intensity_uv16(uint32_t vertices) {
    return build_intensity_polygon(vertices, UvForm::kPacked);
}

// Table entries 15..17: vertex types the background plane does not support. Each is its own `rts; mov #10,r0`.
int32_t ta_background_vertex_type_unsupported() {
    constexpr int32_t kUnsupported = 10;
    return kUnsupported;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C054080, ta_set_background_polygon_intensity_uv, game::gfx::ta_set_background_polygon_intensity_uv)
VS2_GAME_FUNCTION(0x0C054300, ta_set_background_polygon_intensity_uv16, game::gfx::ta_set_background_polygon_intensity_uv16)
VS2_GAME_FUNCTION(0x0C054526, ta_background_type15_unsupported, game::gfx::ta_background_vertex_type_unsupported)
VS2_GAME_FUNCTION(0x0C05452A, ta_background_type16_unsupported, game::gfx::ta_background_vertex_type_unsupported)
VS2_GAME_FUNCTION(0x0C05452E, ta_background_type17_unsupported, game::gfx::ta_background_vertex_type_unsupported)
