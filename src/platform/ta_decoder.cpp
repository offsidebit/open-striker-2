// The tile accelerator's parameter stream decoded, block by block as it arrives, into native frames: polygon
// headers become render::Polygon (the ISP/TSP/TCW words translated into materials in one place), vertices in the
// fifteen TA formats become render::Vertex, sprites and modifier-volume triangles go to the FrameBuilder. One
// frame is kept per TA context (the parameter base the game renders from).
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

static inline uint32_t float_bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
static inline float f32(const uint8_t* p, int w) {
    float f;
    std::memcpy(&f, p + w * 4, 4);
    return f;
}
static inline uint32_t u32(const uint8_t* p, int w) {
    uint32_t v;
    std::memcpy(&v, p + w * 4, 4);
    return v;
}
static inline float uv16f(uint16_t h) {
    uint32_t b = (uint32_t)h << 16;
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

static void decode_vertex(const Header& ps, const uint8_t* p, Vertex& v) {
    v.x = f32(p, 1);
    v.y = f32(p, 2);
    v.z = f32(p, 3);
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
        case 9: base = u32(p, 6); break;
        case 1: {
            uint8_t b[4] = {f2b(f32(p, 5)), f2b(f32(p, 6)), f2b(f32(p, 7)), f2b(f32(p, 4))};
            std::memcpy(v.base, b, 4);
            std::memset(v.offset, 0, 4);
            return;
        }
        case 2:
        case 10: intensity(f32(p, 6), 0); return;
        case 3:
        case 11:
            v.u = f32(p, 4);
            v.v = f32(p, 5);
            base = u32(p, 6);
            offs = u32(p, 7);
            break;
        case 4:
        case 12: {
            uint32_t uv = u32(p, 4);
            v.u = uv16f(uv >> 16);
            v.v = uv16f(uv & 0xFFFF);
            base = u32(p, 6);
            offs = u32(p, 7);
            break;
        }
        case 5:
        case 6: {
            if (ps.vtype == 5) {
                v.u = f32(p, 4);
                v.v = f32(p, 5);
            } else {
                uint32_t uv = u32(p, 4);
                v.u = uv16f(uv >> 16);
                v.v = uv16f(uv & 0xFFFF);
            }
            uint8_t b[4] = {f2b(f32(p, 9)), f2b(f32(p, 10)), f2b(f32(p, 11)), f2b(f32(p, 8))};
            uint8_t o[4] = {f2b(f32(p, 13)), f2b(f32(p, 14)), f2b(f32(p, 15)), f2b(f32(p, 12))};
            std::memcpy(v.base, b, 4);
            std::memcpy(v.offset, o, 4);
            return;
        }
        case 7:
        case 13:
            v.u = f32(p, 4);
            v.v = f32(p, 5);
            intensity(f32(p, 6), f32(p, 7));
            return;
        case 8:
        case 14: {
            uint32_t uv = u32(p, 4);
            v.u = uv16f(uv >> 16);
            v.v = uv16f(uv & 0xFFFF);
            intensity(f32(p, 6), f32(p, 7));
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

// One TA context: its frame and the decoder state between blocks.
class ContextDecoder {
public:
    render::Frame frame;
    render::FrameBuilder builder{frame};

    ContextDecoder() { reset(); }

    void reset() {
        header_ = Header();
        builder.reset(polygon_of(header_, 0));   // vertices before any header: list 0 with all-zero words
        frame.clear();
        list_ = -1;
        sprite_ = false;
        spriteBase_ = 0xFFFFFFFF;
        spriteOffset_ = 0;
        pending_ = false;
    }

    // A sprite as the game computed it (see TaSprite).
    void native_sprite(const TaSprite& s);
    // Another vertex of the current sprite polygon: what a sprite vertex parameter makes of it.
    void native_sprite_vertex(const TaSprite& s);
    // The end of a list.
    void native_end_of_list() {
        builder.finish_strip();
        list_ = -1;
    }
    // A 64-byte vertex as the game computed it.
    void native_vertex64(const TaVertex64& v) {
        uint32_t words[16] = {v.stripEnd ? 0xFFFFFFFFu : 0xE0000000u,
                              float_bits_of(v.x),
                              float_bits_of(v.y),
                              float_bits_of(v.invW),
                              v.u,
                              v.v};
        for (int i = 0; i < 4; ++i) {
            words[8 + i] = float_bits_of(v.colour[i]);
            words[12 + i] = float_bits_of(v.offset[i]);
        }
        parameter(reinterpret_cast<const uint8_t*>(words));
    }
    // A modifier-volume triangle as the game computed it.
    void native_triangle(const TaTriangle& t) {
        uint32_t words[16] = {0xE0000000u};
        for (int i = 0; i < 9; ++i) words[1 + i] = float_bits_of(t.corner[i / 3][i % 3]);
        parameter(reinterpret_cast<const uint8_t*>(words));
    }
    // A polygon header as the game computed it.
    void native_header(const TaHeader& h) {
        uint32_t words[16] = {h.control, h.isp, h.tsp, h.texture};
        if (h.hasFace)
            for (int i = 0; i < 8; ++i) words[8 + i] = float_bits_of(h.face[i]);
        parameter(reinterpret_cast<const uint8_t*>(words));
    }
    // A vertex as the game computed it, for the polygon header already received.
    void native_vertex(const TaVertex& v) {
        // The word layout of a 32-byte vertex parameter, as decode_vertex reads it (the parameter control word is
        // not read: the vertex is in the polygon the header opened).
        uint32_t words[8];
        words[1] = float_bits_of(v.x);
        words[2] = float_bits_of(v.y);
        words[3] = float_bits_of(v.invW);
        words[4] = v.u;
        words[5] = v.v;
        words[6] = v.word6;
        words[7] = v.word7;
        if (list_ == 1 || list_ == 3 || sprite_) {   // a modifier-volume or sprite polygon: the general path
            words[0] = v.stripEnd ? 0xFFFFFFFFu : 0xE0000000u;
            uint32_t padded[16] = {};
            std::memcpy(padded, words, sizeof words);
            parameter(reinterpret_cast<const uint8_t*>(padded));
            return;
        }
        Vertex out;
        decode_vertex(header_, reinterpret_cast<const uint8_t*>(words), out);
        builder.strip_vertex(out, v.stripEnd);
    }
    // Consecutive vertices. The usual kind (floating texture coordinates, an intensity and an offset intensity scaling
    // the polygon's face colours) is converted here, a strip at a time, into the frame's own storage.
    void native_vertices(const TaVertex* v, uint32_t count) {
        if (list_ == 1 || list_ == 3 || sprite_ || (header_.vtype != 7 && header_.vtype != 13)) {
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
        return mesh_space(count, header_, list_, builder.uses_offset());
    }
    // For the polygon of a header with face colours that is not here yet.
    TaMeshSpace mesh_space(uint32_t count, const TaHeader& h) {
        constexpr uint32_t kVolume = 0x40, kColourType = 0x30, kIntensity = 0x20, kOffsetColour = 4;
        if (!h.hasFace || (h.control & (kVolume | kColourType | kOffsetColour)) != (kIntensity | kOffsetColour)) return {};
        const int list = static_cast<int>((h.control >> 24) & 7);
        Header header;
        header.set_words(h.control, h.isp, h.tsp, h.texture);
        header.vtype = vertex_type(h.control, list);
        std::memcpy(header.face, h.face, sizeof header.face);
        std::memcpy(header.faceOffs, h.face + 4, sizeof header.faceOffs);
        header.prepare();
        return mesh_space(count, header, list, true);
    }
    TaMeshSpace mesh_space(uint32_t count, const Header& header, int list, bool usesOffset) {
        TaMeshSpace space;
        if (list == 1 || list == 3 || (header.vtype != 7 && header.vtype != 13) || builder.strip_open()) return space;
        space.first = builder.mesh_vertices(count);
        space.vertices = &frame.vertices[space.first];
        for (int i = 0; i < 3; ++i) {
            space.face[i] = header.face[1 + i];
            space.offset[i] = header.faceOffs[1 + i];
        }
        space.faceAlpha = static_cast<uint32_t>(header.alpha) << 24;
        space.offsetAlpha = static_cast<uint32_t>(header.offsetAlpha) << 24;
        space.usesOffset = usesOffset;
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

    void block(const uint8_t* p) {
        if (pending_) {   // second half of a 64-byte parameter
            std::memcpy(pair_ + 32, p, 32);
            pending_ = false;
            parameter(pair_);
            return;
        }
        if (size_of(p) == 64) {
            std::memcpy(pair_, p, 32);
            pending_ = true;
            return;
        }
        parameter(p);
    }

private:
    // The size of the parameter that starts with block `p`.
    int size_of(const uint8_t* p) const {
        const uint32_t pcw = u32(p, 0);
        switch (pcw >> 29) {
            case 4: {
                const int list = list_ < 0 ? (int)((pcw >> 24) & 7) : list_;
                if (list == 1 || list == 3) return 32;
                const bool volume = pcw & 0x40, offset = pcw & 4;
                const int colour = (pcw >> 4) & 3;
                return (!volume && colour == 2 && offset) || (volume && colour == 2) ? 64 : 32;
            }
            case 7: {
                const bool modifier = list_ == 1 || list_ == 3;
                const int t = header_.vtype;
                return modifier || sprite_ || t == 5 || t == 6 || (t >= 11 && t <= 14) ? 64 : 32;
            }
            default: return 32;
        }
    }

    void parameter(const uint8_t* p) {
        const uint32_t pcw = u32(p, 0);
        switch (pcw >> 29) {
            case 0:   // end of list
                builder.finish_strip();
                list_ = -1;
                break;
            case 4:   // polygon or modifier-volume header
            case 5: { // sprite header
                set_header(pcw, u32(p, 1), u32(p, 2), u32(p, 3));
                sprite_ = (pcw >> 29) == 5;
                if (sprite_) {
                    spriteBase_ = u32(p, 4);
                    spriteOffset_ = u32(p, 5);
                    header_.vtype = 15;
                } else {
                    header_.vtype = vertex_type(pcw, list_);
                    const bool volume = pcw & 0x40, offset = pcw & 4;
                    const int colour = (pcw >> 4) & 3;
                    if (list_ != 1 && list_ != 3) {
                        if (!volume && colour == 2) {
                            if (offset) {
                                for (int k = 0; k < 4; ++k) {
                                    header_.face[k] = f32(p + 32, k);
                                    header_.faceOffs[k] = f32(p + 32, 4 + k);
                                }
                            } else
                                for (int k = 0; k < 4; ++k) header_.face[k] = f32(p, 4 + k);
                        } else if (volume && colour == 2)
                            for (int k = 0; k < 4; ++k) header_.face[k] = f32(p + 32, k);
                    }
                }
                header_.prepare();
                builder.begin_polygon(polygon_of(header_, list_));
                break;
            }
            case 7:   // vertex
                if (list_ == 1 || list_ == 3) {   // modifier-volume triangle: only opaque-list volumes are drawn
                    if (list_ == 1) {
                        Vertex t[3] = {};
                        t[0].x = f32(p, 1);
                        t[0].y = f32(p, 2);
                        t[0].z = f32(p, 3);
                        t[1].x = f32(p, 4);
                        t[1].y = f32(p, 5);
                        t[1].z = f32(p, 6);
                        t[2].x = f32(p, 7);
                        t[2].y = f32(p + 32, 0);
                        t[2].z = f32(p + 32, 1);
                        builder.shadow_triangle(t);
                    }
                } else if (sprite_) {
                    sprite(p);
                } else {
                    Vertex v;
                    decode_vertex(header_, p, v);
                    builder.strip_vertex(v, (pcw & (1u << 28)) != 0);
                }
                break;
            default: break;   // user tile clip, object list set
        }
    }

    // A polygon or sprite header: the list is the one of the first header after the previous end of list.
    void set_header(uint32_t pcw, uint32_t isp, uint32_t tsp, uint32_t tcw) {
        if (list_ < 0) list_ = (pcw >> 24) & 7;
        header_.set_words(pcw, isp, tsp, tcw);
    }

    // A sprite from its vertex parameter: corners A, B, C given, D = A + C - B; one colour pair for the quad.
    void sprite(const uint8_t* p) {
        TaSprite s;
        for (int i = 0; i < 3; ++i) {
            s.x[i] = f32(p, 1 + 3 * i);
            s.y[i] = f32(p, 2 + 3 * i);
            s.depth[i] = f32(p, 3 + 3 * i);
            s.uv[i] = u32(p, 13 + i);
        }
        s.x[3] = f32(p, 10);
        s.y[3] = f32(p, 11);
        Vertex q[4];
        for (int i = 0; i < 3; ++i)
            q[i] = {s.x[i], s.y[i], s.depth[i], uv16f(s.uv[i] >> 16), uv16f(s.uv[i] & 0xFFFF), {}, {}};
        q[3] = {
            s.x[3], s.y[3], s.depth[0] + s.depth[2] - s.depth[1], q[0].u + q[2].u - q[1].u, q[0].v + q[2].v - q[1].v,
            {},     {}};
        quad(q);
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
    uint8_t pair_[64];
    bool pending_ = false;
};

// A sprite as the game computed it: the polygon header, then the quad.
void ContextDecoder::native_sprite(const TaSprite& s) {
    set_header(s.control, s.isp, s.tsp, s.texture);
    sprite_ = true;
    spriteBase_ = s.baseColour;
    spriteOffset_ = s.offsetColour;
    header_.vtype = 15;
    builder.begin_polygon(polygon_of(header_, list_));
    native_sprite_vertex(s);
}

void ContextDecoder::native_sprite_vertex(const TaSprite& s) {
    Vertex q[4];
    for (int i = 0; i < 3; ++i)
        q[i] = {s.x[i], s.y[i], s.depth[i], uv16f(s.uv[i] >> 16), uv16f(s.uv[i] & 0xFFFF), {}, {}};
    q[3] = {s.x[3], s.y[3], s.depth[0] + s.depth[2] - s.depth[1], q[0].u + q[2].u - q[1].u, q[0].v + q[2].v - q[1].v,
            {},     {}};
    quad(q);
}

std::map<uint32_t, std::unique_ptr<ContextDecoder>> g_contexts;
ContextDecoder* g_lastContext = nullptr;   // the context the last parameter went to (--gpu-transform)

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

// The context blocks go to: looked up once per key change, not per block (the map's entries never move).
ContextDecoder& context_for(uint32_t key) {
    static uint32_t cachedKey = 0;
    static ContextDecoder* cached = nullptr;
    if (!cached || key != cachedKey) {
        auto& context = g_contexts[key];
        if (!context) context = std::make_unique<ContextDecoder>();
        cached = context.get();
        cachedKey = key;
    }
    g_lastContext = cached;
    return *cached;
}

void ta_stream_open(uint32_t key) { context_for(key).reset(); }

void ta_stream_block(uint32_t key, const uint8_t* block) { context_for(key).block(block); }

void ta_stream_native_vertex64(uint32_t key, const TaVertex64& vertex) { context_for(key).native_vertex64(vertex); }

void ta_stream_native_triangle(uint32_t key, const TaTriangle& triangle) { context_for(key).native_triangle(triangle); }

void ta_stream_native_header(uint32_t key, const TaHeader& header) { context_for(key).native_header(header); }

void ta_stream_native_vertex(uint32_t key, const TaVertex& vertex) { context_for(key).native_vertex(vertex); }

void ta_stream_native_vertices(uint32_t key, const TaVertex* vertices, uint32_t count) {
    context_for(key).native_vertices(vertices, count);
}

TaMeshSpace ta_stream_mesh_space(uint32_t key, uint32_t count) { return context_for(key).mesh_space(count); }

TaMeshSpace ta_stream_mesh_space(uint32_t key, uint32_t count, const TaHeader& header) {
    return context_for(key).mesh_space(count, header);
}

uint32_t ta_stream_add_vertices(uint32_t key, const render::Vertex* vertices, uint32_t count) {
    render::Frame& frame = context_for(key).frame;
    const uint32_t first = static_cast<uint32_t>(frame.vertices.size());
    frame.vertices.insert(frame.vertices.end(), vertices, vertices + count);
    return first;
}

void ta_stream_mesh_dropped(uint32_t key, uint32_t first) { context_for(key).frame.vertices.resize(first); }

void ta_stream_mesh_triangles(uint32_t key, uint32_t first, const render::MeshTriangle* triangles, uint32_t count,
                              float nearest) {
    context_for(key).builder.mesh_triangles(first, triangles, count, nearest);
}

const render::Vertex& ta_stream_mesh_vertex(uint32_t key, uint32_t position) {
    return context_for(key).frame.vertices[position];
}

void ta_stream_native_sprite(uint32_t key, const TaSprite& sprite) { context_for(key).native_sprite(sprite); }

void ta_stream_native_sprite_vertex(uint32_t key, const TaSprite& sprite) {
    context_for(key).native_sprite_vertex(sprite);
}

void ta_stream_native_end_of_list(uint32_t key) { context_for(key).native_end_of_list(); }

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
