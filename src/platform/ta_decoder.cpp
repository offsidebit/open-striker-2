// The geometry the game hands over, put into native frames as it arrives: polygon headers become render::Polygon (the
// console's material words translated in one place), vertices become render::Vertex, sprites and shadow-volume
// triangles go to the FrameBuilder. One frame is kept per context (the parameter base the game renders from).
#include <emmintrin.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <memory>

#include "frame_builder.h"
#include "ta.h"
#include "gpu_models.h"
#include "ta_decoder.h"

namespace vs2 {

using render::Vertex;

namespace {

static inline uint8_t f2b(float f) {
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return (uint8_t)(f * 255.0f + 0.5f);
}

// What the stream says about the polygon its vertices belong to.
struct Header {
    uint32_t pcw = 0, isp = 0, tsp = 0, tcw = 0;
    float face[4] = {1, 1, 1, 1}, faceOffs[4] = {0, 0, 0, 0};   // ARGB order as given
    int vtype = 0;
    // Derived from the face colours when the header is complete (prepare), for the intensity vertex types.
    uint8_t alpha = 255, offsetAlpha = 0;
    bool uniformFace = true;       // the three colour channels of the face colour are equal
    bool offsetFinite = true;      // so an offset intensity of 0 gives an offset of 0
    void set_words(uint32_t control, uint32_t ispWord, uint32_t tspWord, uint32_t texture) {
        pcw = control;
        tsp = tspWord;
        tcw = texture;
        // The TA mirrors the object-control bits into the ISP word.
        isp = (ispWord & 0xFC1FFFFF) | ((control & 8) ? 1u << 25 : 0) | ((control & 4) ? 1u << 24 : 0) |
              ((control & 2) ? 1u << 23 : 0) | ((control & 1) ? 1u << 22 : 0);
    }
    void prepare() {
        alpha = f2b(face[0]);
        offsetAlpha = f2b(faceOffs[0]);
        uniformFace = face[1] == face[2] && face[1] == face[3];
        offsetFinite = std::isfinite(faceOffs[1]) && std::isfinite(faceOffs[2]) && std::isfinite(faceOffs[3]);
    }
};

static int vertex_type(uint32_t pcw, int list) {
    if (list == 1 || list == 3) return 17;          // modifier volume
    const bool tex = pcw & 8, uv16 = pcw & 1, vol = pcw & 0x40;
    const int col = (pcw >> 4) & 3;
    if (!vol) {
        if (!tex) return col == 0 ? 0 : col == 1 ? 1 : 2;
        if (col == 0) return uv16 ? 4 : 3;
        if (col == 1) return uv16 ? 6 : 5;
        return uv16 ? 8 : 7;
    }
    if (!tex) return col == 0 ? 9 : 10;
    if (col == 0) return uv16 ? 12 : 11;
    return uv16 ? 14 : 13;
}

static inline float float_of(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

static inline float uv16f(uint16_t h) {
    uint32_t b = (uint32_t)h << 16;
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

static void decode_vertex(const Header& ps, const TaVertex& in, Vertex& v) {
    v.x = in.x;
    v.y = in.y;
    v.z = in.invW;
    v.u = v.v = 0;
    uint32_t base = 0xFFFFFFFF, offs = 0;
    auto intensity = [&](float bi, float oi) {
        const uint8_t red = f2b(ps.face[1] * bi);
        uint8_t b[4] = {red, ps.uniformFace ? red : f2b(ps.face[2] * bi), ps.uniformFace ? red : f2b(ps.face[3] * bi),
                        ps.alpha};
        uint8_t o[4] = {0, 0, 0, ps.offsetAlpha};
        if (oi != 0.0f || !ps.offsetFinite) {
            o[0] = f2b(ps.faceOffs[1] * oi);
            o[1] = f2b(ps.faceOffs[2] * oi);
            o[2] = f2b(ps.faceOffs[3] * oi);
        }
        std::memcpy(v.base, b, 4);
        std::memcpy(v.offset, o, 4);
    };
    switch (ps.vtype) {
        case 0:
        case 9: base = in.word6; break;
        case 1: {
            uint8_t b[4] = {f2b(float_of(in.v)), f2b(float_of(in.word6)), f2b(float_of(in.word7)), f2b(float_of(in.u))};
            std::memcpy(v.base, b, 4);
            std::memset(v.offset, 0, 4);
            return;
        }
        case 2:
        case 10: intensity(float_of(in.word6), 0); return;
        case 3:
        case 11:
            v.u = float_of(in.u);
            v.v = float_of(in.v);
            base = in.word6;
            offs = in.word7;
            break;
        case 4:
        case 12: {
            uint32_t uv = in.u;
            v.u = uv16f(uv >> 16);
            v.v = uv16f(uv & 0xFFFF);
            base = in.word6;
            offs = in.word7;
            break;
        }
        case 7:
        case 13:
            v.u = float_of(in.u);
            v.v = float_of(in.v);
            intensity(float_of(in.word6), float_of(in.word7));
            return;
        case 8:
        case 14: {
            uint32_t uv = in.u;
            v.u = uv16f(uv >> 16);
            v.v = uv16f(uv & 0xFFFF);
            intensity(float_of(in.word6), float_of(in.word7));
            return;
        }
    }
    unpack_argb(base, v.base);
    unpack_argb(offs, v.offset);
}

render::Polygon polygon_of(const Header& h, int list) {
    render::Polygon p;
    p.material = material_from_pvr(h.isp, h.tsp, h.tcw, (h.pcw & 0x80) != 0);
    p.drawn = list == 0 || list == 2 || list == 4;
    p.pass = list == 2 ? render::Pass::Translucent : list == 4 ? render::Pass::PunchThrough : render::Pass::Opaque;
    const int cull = (h.isp >> 27) & 3;
    p.cull = cull < 2 ? render::Cull::None : cull == 2 ? render::Cull::NegativeArea : render::Cull::PositiveArea;
    p.gouraud = (h.isp >> 23) & 1;
    return p;
}

}  // namespace

// Geometry on its way into a frame: a context's own, or that of one list built apart, whose vertices are already in the
// frame of the context open meanwhile.
class GeometryDecoder {
public:
    render::Frame frame;
    render::FrameBuilder builder{frame};

    GeometryDecoder() { reset(); }

    void reset() {
        header_ = Header();
        builder.reset(polygon_of(header_, 0));   // vertices before any header: list 0 with all-zero words
        frame.clear();
        list_ = -1;
        sprite_ = false;
        spriteBase_ = 0xFFFFFFFF;
        spriteOffset_ = 0;
    }

    // Starts a list apart, to become part of `context` (null: of none yet).
    void begin_list(GeometryDecoder* context) {
        builder.use_vertices(context ? context->frame.vertices : frame.vertices);
        reset();
    }
    // Adds the triangles of a list built apart, which is empty afterwards.
    void append(GeometryDecoder& list);

    // A sprite as the game computed it (see TaSprite).
    void native_sprite(const TaSprite& s);
    // Another vertex of the current sprite polygon: what a sprite vertex parameter makes of it.
    void native_sprite_vertex(const TaSprite& s);
    // The end of a list.
    void native_end_of_list() {
        builder.finish_strip();
        list_ = -1;
    }
    // A vertex with its colours as floats, as the game computed it.
    void native_vertex64(const TaVertex64& in) {
        if (!polygon_open()) return;
        const bool packed = header_.vtype == 6;   // 16-bit texture coordinates
        Vertex v;
        v.x = in.x;
        v.y = in.y;
        v.z = in.invW;
        v.u = packed ? uv16f(in.u >> 16) : float_of(in.u);
        v.v = packed ? uv16f(in.u & 0xFFFF) : float_of(in.v);
        for (int i = 0; i < 4; ++i) {   // given as alpha, red, green, blue
            v.base[i] = f2b(in.colour[(i + 1) & 3]);
            v.offset[i] = f2b(in.offset[(i + 1) & 3]);
        }
        builder.strip_vertex(v, in.stripEnd);
    }
    // A shadow-volume triangle as the game computed it: only those of the opaque list are drawn.
    void native_triangle(const TaTriangle& in) {
        if (list_ != 1) return;
        Vertex t[3] = {};
        for (int i = 0; i < 3; ++i) {
            t[i].x = in.corner[i][0];
            t[i].y = in.corner[i][1];
            t[i].z = in.corner[i][2];
        }
        builder.shadow_triangle(t);
    }
    // Takes back the last one.
    void drop_triangle() {
        if (list_ == 1) frame.shadowVolumes.resize(frame.shadowVolumes.size() - 3);
    }
    // A polygon header as the game computed it.
    void native_header(const TaHeader& h) {
        set_header(h.control, h.isp, h.tsp, h.texture);
        sprite_ = false;
        header_.vtype = vertex_type(h.control, list_);
        const bool volume = h.control & 0x40, offset = h.control & 4, faceColour = ((h.control >> 4) & 3) == 2;
        if (list_ != 1 && list_ != 3 && faceColour)
            for (int i = 0; i < 4; ++i) {
                header_.face[i] = h.hasFace ? h.face[i] : 0.0f;
                if (!volume && offset) header_.faceOffs[i] = h.hasFace ? h.face[4 + i] : 0.0f;
            }
        header_.prepare();
        builder.begin_polygon(polygon_of(header_, list_));
    }
    // A vertex as the game computed it, for the polygon header already received.
    void native_vertex(const TaVertex& v) {
        if (!polygon_open()) return;
        Vertex out;
        decode_vertex(header_, v, out);
        builder.strip_vertex(out, v.stripEnd);
    }
    // Consecutive vertices. The usual kind (floating texture coordinates, an intensity and an offset intensity scaling
    // the polygon's face colours) is converted here, a strip at a time, into the frame's own storage.
    void native_vertices(const TaVertex* v, uint32_t count) {
        if (!polygon_open() || (header_.vtype != 7 && header_.vtype != 13)) {
            for (uint32_t i = 0; i < count; ++i) native_vertex(v[i]);
            return;
        }
        const __m128 face = _mm_setr_ps(header_.face[1], header_.face[2], header_.face[3], 0.0f);
        const __m128 offset = _mm_setr_ps(header_.faceOffs[1], header_.faceOffs[2], header_.faceOffs[3], 0.0f);
        const __m128i alpha = _mm_setr_epi8(0, 0, 0, static_cast<char>(header_.alpha), 0, 0, 0,
                                            static_cast<char>(header_.offsetAlpha), 0, 0, 0, 0, 0, 0, 0, 0);
        // f2b on four lanes: clamped to 0..1 (not a number: 0), scaled to 0..255, rounded.
        const auto bytes = [](__m128 colour, float scale) {
            __m128 c = _mm_mul_ps(colour, _mm_set1_ps(scale));
            c = _mm_min_ps(_mm_max_ps(c, _mm_setzero_ps()), _mm_set1_ps(1.0f));
            return _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(c, _mm_set1_ps(255.0f)), _mm_set1_ps(0.5f)));
        };
        while (count != 0) {
            uint32_t length = 1;
            while (length < count && !v[length - 1].stripEnd) ++length;
            Vertex* out = builder.strip_space(length);
            for (uint32_t i = 0; i < length; ++i) {
                static_assert(offsetof(TaVertex, v) == 16 && offsetof(Vertex, v) == 16 && offsetof(Vertex, base) == 20 &&
                              offsetof(Vertex, offset) == 24);
                std::memcpy(&out[i].x, &v[i].x, 20);   // x, y, 1/w, u, v
                float intensity, offsetIntensity;
                std::memcpy(&intensity, &v[i].word6, 4);
                std::memcpy(&offsetIntensity, &v[i].word7, 4);
                const __m128i words = _mm_packs_epi32(bytes(face, intensity), bytes(offset, offsetIntensity));
                _mm_storel_epi64(reinterpret_cast<__m128i*>(out[i].base),
                                 _mm_or_si128(_mm_packus_epi16(words, words), alpha));
            }
            const bool ended = v[length - 1].stripEnd;
            v += length;
            count -= length;
            if (ended) builder.finish_strip();
        }
    }
    TaMeshSpace mesh_space(uint32_t count) {
        if (sprite_) return {};
        TaMeshSpace space;
        if (list_ == 1 || list_ == 3 || (header_.vtype != 7 && header_.vtype != 13) || builder.strip_open()) return space;
        space.first = builder.mesh_vertices(count);
        space.vertices = const_cast<Vertex*>(&builder.vertices()[space.first]);
        for (int i = 0; i < 3; ++i) {
            space.face[i] = header_.face[1 + i];
            space.offset[i] = header_.faceOffs[1 + i];
        }
        space.faceAlpha = static_cast<uint32_t>(header_.alpha) << 24;
        space.offsetAlpha = static_cast<uint32_t>(header_.offsetAlpha) << 24;
        space.usesOffset = builder.uses_offset();
        return space;
    }
    // --gpu-transform (render/gpu_models.h): a mesh block for the polygon the last header opened, with its colours.
    void native_gpu_draw(render::GpuDraw& d) {
        for (int i = 0; i < 4; ++i) {
            d.face[i] = header_.face[i];
            d.faceOffset[i] = header_.faceOffs[i];
        }
        d.uniformFace = header_.uniformFace;
        builder.gpu_draw(d);
    }

private:
    // Whether vertices belong to a polygon (a shadow volume or a sprite takes none).
    bool polygon_open() const { return list_ != 1 && list_ != 3 && !sprite_; }

    // A polygon or sprite header: the list is the one of the first header after the previous end of list.
    void set_header(uint32_t pcw, uint32_t isp, uint32_t tsp, uint32_t tcw) {
        if (list_ < 0) list_ = (pcw >> 24) & 7;
        header_.set_words(pcw, isp, tsp, tcw);
    }

    void quad(Vertex q[4]) {
        for (int i = 0; i < 4; ++i) {
            unpack_argb(spriteBase_, q[i].base);
            unpack_argb(spriteOffset_, q[i].offset);
        }
        builder.sprite(q);
    }

    Header header_;
    int list_ = -1;
    bool sprite_ = false;
    uint32_t spriteBase_ = 0xFFFFFFFF, spriteOffset_ = 0;
};

// A sprite as the game computed it: the polygon header, then the quad.
void GeometryDecoder::native_sprite(const TaSprite& s) {
    set_header(s.control, s.isp, s.tsp, s.texture);
    sprite_ = true;
    spriteBase_ = s.baseColour;
    spriteOffset_ = s.offsetColour;
    header_.vtype = 15;
    builder.begin_polygon(polygon_of(header_, list_));
    native_sprite_vertex(s);
}

void GeometryDecoder::native_sprite_vertex(const TaSprite& s) {
    Vertex q[4];
    for (int i = 0; i < 3; ++i)
        q[i] = {s.x[i], s.y[i], s.depth[i], uv16f(s.uv[i] >> 16), uv16f(s.uv[i] & 0xFFFF), {}, {}};
    q[3] = {s.x[3], s.y[3], s.depth[0] + s.depth[2] - s.depth[1], q[0].u + q[2].u - q[1].u, q[0].v + q[2].v - q[1].v,
            {},     {}};
    quad(q);
}

void GeometryDecoder::append(GeometryDecoder& list) {
    builder.finish_strip();
    list.builder.finish_strip();
    render::Frame& from = list.frame;
    const uint32_t indexBase = static_cast<uint32_t>(frame.indices.size());
    const int32_t gpuBase = static_cast<int32_t>(frame.gpuDraws.size());
    uint32_t vertexBase = 0;
    if (!list.builder.shares_vertices()) {
        vertexBase = static_cast<uint32_t>(frame.vertices.size());
        frame.vertices.insert(frame.vertices.end(), from.vertices.begin(), from.vertices.end());
    }
    frame.indices.insert(frame.indices.end(), from.indices.begin(), from.indices.end());
    if (vertexBase != 0)
        for (size_t i = indexBase; i < frame.indices.size(); ++i) frame.indices[i] += vertexBase;
    for (render::Draw& draw : from.draws) {
        draw.first += draw.gpu < 0 ? indexBase : 0;
        if (draw.gpu >= 0) draw.gpu += gpuBase;
        // As within one list: triangles of the material drawn last join its draw.
        if (&draw == from.draws.data() && draw.gpu < 0 && !frame.draws.empty() && frame.draws.back().gpu < 0 &&
            frame.draws.back().pass == draw.pass && !(frame.draws.back().material != draw.material))
            frame.draws.back().count += draw.count;
        else
            frame.draws.push_back(draw);
    }
    frame.shadowVolumes.insert(frame.shadowVolumes.end(), from.shadowVolumes.begin(), from.shadowVolumes.end());
    frame.gpuDraws.insert(frame.gpuDraws.end(), from.gpuDraws.begin(), from.gpuDraws.end());
    list_ = list.list_;
    from.clear();
}

namespace {

std::map<uint32_t, std::unique_ptr<GeometryDecoder>> g_contexts;
GeometryDecoder* g_lastContext = nullptr;   // the context the last parameter went to (--gpu-transform)

}  // namespace

render::Material material_from_pvr(uint32_t isp, uint32_t tsp, uint32_t tcw, bool shadowReceiver) {
    using namespace render;
    Material m;
    m.depthCompare = static_cast<Compare>((isp >> 29) & 7);
    m.depthWrite = ((isp >> 26) & 1) == 0;
    m.shadowReceiver = shadowReceiver;
    m.source = static_cast<BlendFactor>((tsp >> 29) & 7);
    m.destination = static_cast<BlendFactor>((tsp >> 26) & 7);
    m.useVertexAlpha = (tsp >> 20) & 1;
    m.fog = static_cast<Fog>((tsp >> 22) & 3);
    m.offsetColour = (isp >> 24) & 1;
    // The wrap modes also shape untextured sprites (widescreen backdrops), so they are always decoded.
    const uint32_t clamp = (tsp >> 15) & 3, flip = (tsp >> 17) & 3;   // bit 1: U, bit 0: V
    m.wrapU = (clamp & 2) ? Wrap::Clamp : (flip & 2) ? Wrap::Mirror : Wrap::Repeat;
    m.wrapV = (clamp & 1) ? Wrap::Clamp : (flip & 1) ? Wrap::Mirror : Wrap::Repeat;
    m.textured = (isp >> 25) & 1;
    if (m.textured) {
        m.shading = static_cast<TextureShading>((tsp >> 6) & 3);
        m.ignoreTextureAlpha = (tsp >> 19) & 1;
        m.filtered = ((tsp >> 13) & 3) != 0;
        m.texture = {tcw, static_cast<uint8_t>(tsp & 0x3F)};
    }
    return m;
}

GeometryDecoder& ta_geometry_of_context(uint32_t key) {
    auto& context = g_contexts[key];
    if (!context) context = std::make_unique<GeometryDecoder>();
    g_lastContext = context.get();
    return *context;
}
void ta_geometry_open(GeometryDecoder& context) { context.reset(); }

GeometryDecoder* ta_geometry_new_list() { return new GeometryDecoder; }
void ta_geometry_begin_list(GeometryDecoder& list, GeometryDecoder* context) { list.begin_list(context); }
void ta_geometry_detach_list(GeometryDecoder& list) { list.builder.own_vertices(); }
void ta_geometry_append_list(GeometryDecoder& context, GeometryDecoder& list) { context.append(list); }

void ta_geometry_header(GeometryDecoder& to, const TaHeader& header) { to.native_header(header); }
void ta_geometry_vertex(GeometryDecoder& to, const TaVertex& vertex) { to.native_vertex(vertex); }
void ta_geometry_vertices(GeometryDecoder& to, const TaVertex* vertices, uint32_t count) { to.native_vertices(vertices, count); }
void ta_geometry_vertex64(GeometryDecoder& to, const TaVertex64& vertex) { to.native_vertex64(vertex); }
void ta_geometry_triangle(GeometryDecoder& to, const TaTriangle& triangle) { to.native_triangle(triangle); }
void ta_geometry_drop_triangle(GeometryDecoder& to) { to.drop_triangle(); }
void ta_geometry_sprite(GeometryDecoder& to, const TaSprite& sprite) { to.native_sprite(sprite); }
void ta_geometry_sprite_vertex(GeometryDecoder& to, const TaSprite& sprite) { to.native_sprite_vertex(sprite); }
void ta_geometry_end_of_list(GeometryDecoder& to) { to.native_end_of_list(); }

TaMeshSpace ta_geometry_mesh_space(GeometryDecoder& to, uint32_t count) { return to.mesh_space(count); }
void ta_geometry_mesh_dropped(GeometryDecoder& to, uint32_t first) { to.builder.drop_vertices(first); }
void ta_geometry_mesh_triangles(GeometryDecoder& to, uint32_t first, const render::MeshTriangle* triangles, uint32_t count,
                                float nearest) {
    to.builder.mesh_triangles(first, triangles, count, nearest);
}
const render::Vertex& ta_geometry_mesh_vertex(const GeometryDecoder& to, uint32_t position) {
    return to.builder.vertices()[position];
}

void ta_stream_native_gpu_draw(render::GpuDraw& draw) {
    if (g_lastContext) g_lastContext->native_gpu_draw(draw);
}

render::Frame* ta_stream_frame(uint32_t key) {
    auto it = g_contexts.find(key);
    if (it == g_contexts.end()) return nullptr;
    it->second->builder.finish_strip();
    return &it->second->frame;
}

}  // namespace vs2
