// Background-plane builders of the intensity vertex types (entries 13 and 14 of kmSetBackGroundPlane's table of one
// builder per vertex type at 0C18ADBC, see sdk/kamui_render.cpp), and the three entries after them, which reject
// their vertex types. The first builder of the table, ta_set_background_polygon, is in ta_background.cpp.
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
// The three words after the header store the optional parts of a vertex and return the next word index.
constexpr uint32_t kStoreOffsetIntensity = 0x0C0526A8;  // gfx_ta_store_isp_flag_word(isp, index, word)
constexpr uint32_t kStoreUvPair = 0x0C0526BC;           // gfx_ta_store_isp_flag_pair(isp, index, packed uv)
constexpr uint32_t kStoreUvWords = 0x0C0526F0;          // gfx_ta_store_isp_flag_masked(isp, index, u, v)

// The vertex record.
constexpr uint32_t kX = 4, kY = 8, kZ = 12, kU = 16, kV = 20, kIntensity = 24, kOffsetIntensity = 28;
constexpr uint32_t kVertexCount = 3;

// The original saves r9..r14, fr15 and pr (32 bytes) under its own frame.
constexpr uint32_t kSavedBytes = 32;

enum class UvForm { kTwoWords, kPacked };

// A float intensity (0..1) scaled to a byte, truncated as ftrc does, and replicated into all four bytes.
uint32_t replicated_intensity(uint32_t vertex, uint32_t field) {
    constexpr float kByteScale = 255.0f;  // 0x437F0000
    const uint32_t level = op_ftrc(load<float>(vertex + field) * kByteScale);
    return level << 24 | level << 16 | level << 8 | level;
}

// Shared body of both builders: the header words, then per vertex x, y, z, the UV words (when the header's
// textured bit is set), the intensity and the offset intensity (when the header's offset bit is set). `pointers`
// holds the frame copies of the three vertex pointers, which the original reads back for every field.
int32_t build_intensity_polygon(uint32_t vertices, uint32_t pointers, UvForm uvForm, uint32_t scratch) {
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        store<uint32_t>(pointers + 4 * i, load<uint32_t>(vertices + 4 * i));
    }
    const uint32_t isp_word = load<uint32_t>(kHeaderWords);
    const uint32_t header_middle = load<uint32_t>(kHeaderWords + 4);
    const uint32_t header_last = load<uint32_t>(kHeaderWords + 8);

    uint32_t word = 0;
    const auto emit = [&word](uint32_t value) { store<uint32_t>(kPolygon + 4 * word++, value); };
    emit(isp_word);
    emit(header_middle);
    emit(header_last);
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        const uint32_t slot = pointers + 4 * i;
        for (uint32_t field : {kX, kY, kZ}) emit(load<uint32_t>(load<uint32_t>(slot) + field));
        if (uvForm == UvForm::kTwoWords) {
            // The 16-byte-frame variant parks the vertex pointer at @(0,r15) and reads u through that copy.
            const uint32_t vertex = load<uint32_t>(slot);
            store<uint32_t>(scratch, vertex);
            const uint32_t v = load<uint32_t>(vertex + kV);
            const uint32_t u = load<uint32_t>(load<uint32_t>(scratch) + kU);
            word = call_game<uint32_t>(kStoreUvWords, isp_word, word, u, v);
        } else {
            word = call_game<uint32_t>(kStoreUvPair, isp_word, word, load<uint32_t>(load<uint32_t>(slot) + kU));
        }
        emit(replicated_intensity(load<uint32_t>(slot), kIntensity));
        const uint32_t offset = replicated_intensity(load<uint32_t>(slot), kOffsetIntensity);
        word = call_game<uint32_t>(kStoreOffsetIntensity, isp_word, word, offset);
    }
    store<uint32_t>(kPolygonBytes, word << 2);
    call_game(kSetIspFlags, call_game<uint32_t>(kClassify, isp_word), 0u, 0u);
    store<uint32_t>(kBackgroundDepth, load<uint32_t>(load<uint32_t>(pointers) + kZ));
    return 0;
}

}  // namespace

// Builder for the intensity vertex type with two-word UVs: frame of 16 bytes (a scratch word, then the three vertex
// pointers). Returns 0.
int32_t ta_set_background_polygon_intensity_uv(uint32_t vertices) {
    constexpr uint32_t kLocalBytes = 16, kScratch = 0, kPointers = 4;
    GuestFrame frame(kSavedBytes + kLocalBytes);
    return build_intensity_polygon(vertices, frame[kPointers], UvForm::kTwoWords, frame[kScratch]);
}

// Builder for the intensity vertex type with a packed (16-bit) UV word: frame of 12 bytes (the three vertex
// pointers). Returns 0.
int32_t ta_set_background_polygon_intensity_uv16(uint32_t vertices) {
    constexpr uint32_t kLocalBytes = 12, kPointers = 0;
    GuestFrame frame(kSavedBytes + kLocalBytes);
    return build_intensity_polygon(vertices, frame[kPointers], UvForm::kPacked, 0);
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
