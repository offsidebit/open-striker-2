// The background-plane builders of Kamui's kmSetBackGroundPlane for vertex types 3..12: the table at 0C18ADBC holds
// one routine per vertex type (km_set_background_plane, sdk/kamui_render.cpp, calls entry `vertexType` with the
// array of three vertex pointers). Type 0 is ta_set_background_polygon (ta_background.cpp); types 1 and 2 are
// 0C052904 and 0C052B00.
//
// Each builder writes the background polygon at 0C23A700: the three header words of the current polygon state
// (0C23A7FC..0C23A804), then per vertex x, y and z (+4, +8, +12) and the fields of its vertex type. The textured
// types hand their UV and offset-colour fields to the ISP helpers, which store them only when the header's ISP word
// enables them and return the next word index. Each builder then stores the polygon length in bytes (0C23A7F8),
// sets the ISP flags for the header's polygon type, and keeps the first vertex's z as the ISP_BACKGND_D shadow
// (0C23A80C). All return 0. Several original quirks (fields read from the first vertex for every vertex, a word
// stored twice) are kept and marked where they happen.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kHeaderWords = 0x0C23A7FC;   // ISP word, then the two other header words
constexpr uint32_t kPolygon = 0x0C23A700, kPolygonBytes = 0x0C23A7F8, kBackgroundDepth = 0x0C23A80C;

// Vertex record fields.
constexpr uint32_t kVertexX = 4, kVertexY = 8, kVertexZ = 12;
constexpr uint32_t kVertexCount = 3;

// ISP helpers (leaf routines; arguments in r4..r7, the next word index in r0).
constexpr uint32_t kStoreOffsetWord = 0x0C0526A8;  // gfx_ta_store_isp_flag_word(isp, index, offset colour)
constexpr uint32_t kStoreUv16 = 0x0C0526BC;        // gfx_ta_store_isp_flag_pair(isp, index, packed 16-bit u/v)
constexpr uint32_t kStoreUv = 0x0C0526F0;          // gfx_ta_store_isp_flag_masked(isp, index, u, v)
constexpr uint32_t kClassify = 0x0C05268A;         // ta_classify_polygon_type(isp word) -> type
constexpr uint32_t kSetIspFlags = 0x0C052660;      // ta_set_isp_flags(type, a, b)

constexpr float kColourScale = 255.0f;

// A float colour (alpha, red, green, blue at +0..+12 of `fields`) packed as ARGB8888, each channel truncated from
// channel * 255 (ftrc, saturating) and ORed in unmasked as the original does.
uint32_t packed_float_colour(uint32_t fields) {
    const uint32_t alpha = op_ftrc(load<float>(fields + 0) * kColourScale);
    const uint32_t red = op_ftrc(load<float>(fields + 4) * kColourScale);
    const uint32_t green = op_ftrc(load<float>(fields + 8) * kColourScale);
    const uint32_t blue = op_ftrc(load<float>(fields + 12) * kColourScale);
    return alpha << 24 | red << 16 | green << 8 | blue;
}

// An intensity (float at `field`) truncated from intensity * 255 and replicated into all four bytes.
uint32_t packed_intensity(uint32_t field) {
    const uint32_t level = op_ftrc(load<float>(field) * kColourScale);
    return level << 24 | level << 16 | level << 8 | level;
}

// The background polygon being written, word by word.
class BackgroundPolygon {
public:
    BackgroundPolygon()
        : isp_(load<uint32_t>(kHeaderWords)),
          header1_(load<uint32_t>(kHeaderWords + 4)),
          header2_(load<uint32_t>(kHeaderWords + 8)) {
        emit(isp_);
        emit(header1_);
        emit(header2_);
    }
    uint32_t header1() const { return header1_; }

    void emit(uint32_t word) { store<uint32_t>(kPolygon + 4 * index_++, word); }
    void emit_position(uint32_t vertex) {
        emit(load<uint32_t>(vertex + kVertexX));
        emit(load<uint32_t>(vertex + kVertexY));
        emit(load<uint32_t>(vertex + kVertexZ));
    }
    void emit_uv(uint32_t u, uint32_t v) { index_ = call_game<uint32_t>(kStoreUv, isp_, index_, u, v); }
    void emit_uv16(uint32_t uv) { index_ = call_game<uint32_t>(kStoreUv16, isp_, index_, uv); }
    void emit_offset_colour(uint32_t colour) { index_ = call_game<uint32_t>(kStoreOffsetWord, isp_, index_, colour); }

    // Length, ISP flags for the polygon type, background depth from the first vertex.
    int32_t finish(uint32_t firstVertex) {
        store<uint32_t>(kPolygonBytes, index_ * 4);
        call_game(kSetIspFlags, call_game<uint32_t>(kClassify, isp_), 0u, 0u);
        store<uint32_t>(kBackgroundDepth, load<uint32_t>(firstVertex + kVertexZ));
        return 0;
    }

private:
    uint32_t isp_, header1_, header2_;
    uint32_t index_ = 0;
};

// The original keeps the three vertex pointers in its frame from `offset` on (reads them back from there).
struct VertexPointers {
    uint32_t vertex[kVertexCount];
    VertexPointers(uint32_t vertices, uint32_t frameSlot) {
        for (uint32_t i = 0; i < kVertexCount; ++i) {
            vertex[i] = load<uint32_t>(vertices + 4 * i);
            store<uint32_t>(frameSlot + 4 * i, vertex[i]);
        }
    }
};

// Frames (saved registers and pr above the locals): 40 = five registers, pr, a scratch word and the pointers;
// 36 = the same without the scratch word; 48 / 44 add r9 and fr15; 28 = two registers, pr, a header word and the
// pointers. The scratch word (+0) receives the current vertex pointer before each kStoreUv call.
constexpr uint32_t kScratch = 0;

}  // namespace

// Vertex type 3 (also type 11, 0C053D40, an identical copy): float u and v (+16, +20), packed base colour (+24) and
// offset colour (+28).
int32_t ta_set_background_polygon_type3(uint32_t vertices) {
    const GuestFrame frame(40);
    const VertexPointers v(vertices, frame[4]);
    BackgroundPolygon polygon;
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        store<uint32_t>(frame[kScratch], vertex);
        polygon.emit_uv(load<uint32_t>(vertex + 16), load<uint32_t>(vertex + 20));
        polygon.emit(load<uint32_t>(vertex + 24));
        polygon.emit_offset_colour(load<uint32_t>(vertex + 28));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 4: packed 16-bit u/v (+16), packed base colour (+24) and offset colour (+28). The original takes the
// offset colour of the first vertex for all three.
int32_t ta_set_background_polygon_type4(uint32_t vertices) {
    const GuestFrame frame(36);
    const VertexPointers v(vertices, frame[0]);
    BackgroundPolygon polygon;
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        polygon.emit_uv16(load<uint32_t>(vertex + 16));
        polygon.emit(load<uint32_t>(vertex + 24));
        polygon.emit_offset_colour(load<uint32_t>(v.vertex[0] + 28));   // first vertex's, as the original
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 5: float u and v (+16, +20), float base colour (+32..+44) and float offset colour (+48..+60).
int32_t ta_set_background_polygon_type5(uint32_t vertices) {
    const GuestFrame frame(48);
    const VertexPointers v(vertices, frame[4]);
    BackgroundPolygon polygon;
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        store<uint32_t>(frame[kScratch], vertex);
        polygon.emit_uv(load<uint32_t>(vertex + 16), load<uint32_t>(vertex + 20));
        polygon.emit(packed_float_colour(vertex + 32));
        polygon.emit_offset_colour(packed_float_colour(vertex + 48));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 6: packed 16-bit u/v (+16), float base colour (+32..+44) and float offset colour (+48..+60). The
// original takes the u/v of the first vertex for all three.
int32_t ta_set_background_polygon_type6(uint32_t vertices) {
    const GuestFrame frame(44);
    const VertexPointers v(vertices, frame[0]);
    BackgroundPolygon polygon;
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        polygon.emit_uv16(load<uint32_t>(v.vertex[0] + 16));   // first vertex's, as the original
        polygon.emit(packed_float_colour(vertex + 32));
        polygon.emit_offset_colour(packed_float_colour(vertex + 48));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 7: float u and v (+16, +20), base intensity (+24) and offset intensity (+28). After the first
// vertex the original stores its offset intensity once more, unconditionally, as an extra word.
int32_t ta_set_background_polygon_type7(uint32_t vertices) {
    const GuestFrame frame(48);
    const VertexPointers v(vertices, frame[4]);
    BackgroundPolygon polygon;
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        const uint32_t vertex = v.vertex[i];
        polygon.emit_position(vertex);
        store<uint32_t>(frame[kScratch], vertex);
        polygon.emit_uv(load<uint32_t>(vertex + 16), load<uint32_t>(vertex + 20));
        polygon.emit(packed_intensity(vertex + 24));
        polygon.emit_offset_colour(packed_intensity(vertex + 28));
        if (i == 0) polygon.emit(packed_intensity(vertex + 28));   // the original's extra word
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 8: packed 16-bit u/v (+16), base intensity (+24) and offset intensity (+28). The original takes the
// u/v of the first vertex for all three.
int32_t ta_set_background_polygon_type8(uint32_t vertices) {
    const GuestFrame frame(44);
    const VertexPointers v(vertices, frame[0]);
    BackgroundPolygon polygon;
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        polygon.emit_uv16(load<uint32_t>(v.vertex[0] + 16));   // first vertex's, as the original
        polygon.emit(packed_intensity(vertex + 24));
        polygon.emit_offset_colour(packed_intensity(vertex + 28));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 9: untextured, packed colour (+16); always 15 words.
int32_t ta_set_background_polygon_type9(uint32_t vertices) {
    const GuestFrame frame(28);
    const VertexPointers v(vertices, frame[4]);
    BackgroundPolygon polygon;
    store<uint32_t>(frame[0], polygon.header1());   // the original keeps the second header word in its frame
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        polygon.emit(load<uint32_t>(vertex + 16));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 10: untextured, intensity (+16); always 15 words.
int32_t ta_set_background_polygon_type10(uint32_t vertices) {
    const GuestFrame frame(28);
    const VertexPointers v(vertices, frame[4]);
    BackgroundPolygon polygon;
    store<uint32_t>(frame[0], polygon.header1());   // the original keeps the second header word in its frame
    for (const uint32_t vertex : v.vertex) {
        polygon.emit_position(vertex);
        polygon.emit(packed_intensity(vertex + 16));
    }
    return polygon.finish(v.vertex[0]);
}

// Vertex type 12: packed 16-bit u/v (+16), packed base colour (+24) and offset colour (+28). The original takes
// the second vertex's u/v from the first vertex.
int32_t ta_set_background_polygon_type12(uint32_t vertices) {
    const GuestFrame frame(36);
    const VertexPointers v(vertices, frame[0]);
    BackgroundPolygon polygon;
    for (uint32_t i = 0; i < kVertexCount; ++i) {
        const uint32_t vertex = v.vertex[i];
        polygon.emit_position(vertex);
        const uint32_t uvVertex = i == 1 ? v.vertex[0] : vertex;   // as the original
        polygon.emit_uv16(load<uint32_t>(uvVertex + 16));
        polygon.emit(load<uint32_t>(vertex + 24));
        polygon.emit_offset_colour(load<uint32_t>(vertex + 28));
    }
    return polygon.finish(v.vertex[0]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C052C64, ta_set_background_polygon_type3, game::gfx::ta_set_background_polygon_type3)
VS2_GAME_FUNCTION(0x0C052E00, ta_set_background_polygon_type4, game::gfx::ta_set_background_polygon_type4)
VS2_GAME_FUNCTION(0x0C052F80, ta_set_background_polygon_type5, game::gfx::ta_set_background_polygon_type5)
VS2_GAME_FUNCTION(0x0C053280, ta_set_background_polygon_type6, game::gfx::ta_set_background_polygon_type6)
VS2_GAME_FUNCTION(0x0C053560, ta_set_background_polygon_type7, game::gfx::ta_set_background_polygon_type7)
VS2_GAME_FUNCTION(0x0C053800, ta_set_background_polygon_type8, game::gfx::ta_set_background_polygon_type8)
VS2_GAME_FUNCTION(0x0C053A80, ta_set_background_polygon_type9, game::gfx::ta_set_background_polygon_type9)
VS2_GAME_FUNCTION(0x0C053B88, ta_set_background_polygon_type10, game::gfx::ta_set_background_polygon_type10)
VS2_GAME_FUNCTION(0x0C053D40, ta_set_background_polygon_type11, game::gfx::ta_set_background_polygon_type3)
VS2_GAME_FUNCTION(0x0C053EC0, ta_set_background_polygon_type12, game::gfx::ta_set_background_polygon_type12)
