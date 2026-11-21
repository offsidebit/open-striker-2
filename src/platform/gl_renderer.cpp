// PVR2 renderer: TA display lists -> OpenGL 3.3.
#include <chrono>
#include <algorithm>
#include <string>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>
#include <vector>
#include "dc.h"
#include "gl.h"
#include "ta.h"

using namespace vs2gl;

namespace vs2 {

uint32_t g_vramPageGen[kVramSize / 4096];
// Enhancements over the original hardware (configurable from the frontend).
int g_msaa = 4;            // multisample anti-aliasing (the PVR2 had none)
bool g_aniso = true;       // mipmaps + anisotropic filtering on filtered textures   // bumped on every VRAM write (texture cache invalidation)

// ---------------------------------------------------------------------------
// GPU vertex + draw batches
struct GVert { float x, y, z, u, v; uint8_t base[4], offs[4]; float overlay2d = 0; };

// The game's 2D overlay layer (HUD, menus, banners) is drawn screen-parallel at
// a fixed depth (1/w ~ 500). A triangle belongs to it only if all three
// vertices share that depth; 3D geometry near the camera can reach large 1/w
// too, but never with equal depth on all corners of a ground/wall triangle.
static inline bool is_overlay_tri(const GVert& a, const GVert& b, const GVert& c) {
    if (a.z < 256.0f || b.z < 256.0f || c.z < 256.0f) return false;
    if (std::fabs(a.z - 500.0f) < 0.5f) return false;   // vertices the game clipped at its near plane
    const float tol = a.z * 1e-4f;
    return std::fabs(a.z - b.z) <= tol && std::fabs(a.z - c.z) <= tol;
}
struct Batch { uint32_t isp, tsp, tcw; int list; uint32_t first, count; bool shadow = false; };

static std::vector<GVert> g_verts;
static std::vector<Batch> g_batches;
static std::vector<GVert> g_modTris;      // opaque modifier-volume triangles

// ---------------------------------------------------------------------------
// colour helpers
static inline void unpack_argb(uint32_t c, uint8_t out[4]) {   // -> RGBA
    out[0] = (c >> 16) & 0xFF; out[1] = (c >> 8) & 0xFF; out[2] = c & 0xFF; out[3] = c >> 24;
}
static inline uint8_t f2b(float f) { f = f < 0 ? 0 : f > 1 ? 1 : f; return (uint8_t)(f * 255.0f + 0.5f); }

// ---------------------------------------------------------------------------
// TA stream -> triangles
struct PolyState {
    uint32_t pcw = 0, isp = 0, tsp = 0, tcw = 0;
    float face[4] = {1, 1, 1, 1}, faceOffs[4] = {0, 0, 0, 0};   // ARGB order as given
    int vtype = 0;
    int list = 0;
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

static inline float f32(const uint8_t* p, int w) { float f; std::memcpy(&f, p + w * 4, 4); return f; }
static inline uint32_t u32(const uint8_t* p, int w) { uint32_t v; std::memcpy(&v, p + w * 4, 4); return v; }
static inline float uv16f(uint16_t h) { uint32_t b = (uint32_t)h << 16; float f; std::memcpy(&f, &b, 4); return f; }

static void decode_vertex(const PolyState& ps, const uint8_t* p, GVert& v) {
    v.x = f32(p, 1); v.y = f32(p, 2); v.z = f32(p, 3);
    v.u = v.v = 0;
    uint32_t base = 0xFFFFFFFF, offs = 0;
    auto intensity = [&](float bi, float oi) {
        uint8_t b[4] = {f2b(ps.face[1] * bi), f2b(ps.face[2] * bi), f2b(ps.face[3] * bi), f2b(ps.face[0])};
        uint8_t o[4] = {f2b(ps.faceOffs[1] * oi), f2b(ps.faceOffs[2] * oi), f2b(ps.faceOffs[3] * oi), f2b(ps.faceOffs[0])};
        std::memcpy(v.base, b, 4); std::memcpy(v.offs, o, 4);
    };
    switch (ps.vtype) {
    case 0: case 9: base = u32(p, 6); break;
    case 1: { uint8_t b[4] = {f2b(f32(p, 5)), f2b(f32(p, 6)), f2b(f32(p, 7)), f2b(f32(p, 4))}; std::memcpy(v.base, b, 4); std::memset(v.offs, 0, 4); return; }
    case 2: case 10: intensity(f32(p, 6), 0); return;
    case 3: case 11: v.u = f32(p, 4); v.v = f32(p, 5); base = u32(p, 6); offs = u32(p, 7); break;
    case 4: case 12: { uint32_t uv = u32(p, 4); v.u = uv16f(uv >> 16); v.v = uv16f(uv & 0xFFFF); base = u32(p, 6); offs = u32(p, 7); break; }
    case 5: case 6: {
        if (ps.vtype == 5) { v.u = f32(p, 4); v.v = f32(p, 5); }
        else { uint32_t uv = u32(p, 4); v.u = uv16f(uv >> 16); v.v = uv16f(uv & 0xFFFF); }
        uint8_t b[4] = {f2b(f32(p, 9)), f2b(f32(p, 10)), f2b(f32(p, 11)), f2b(f32(p, 8))};
        uint8_t o[4] = {f2b(f32(p, 13)), f2b(f32(p, 14)), f2b(f32(p, 15)), f2b(f32(p, 12))};
        std::memcpy(v.base, b, 4); std::memcpy(v.offs, o, 4);
        return;
    }
    case 7: case 13: v.u = f32(p, 4); v.v = f32(p, 5); intensity(f32(p, 6), f32(p, 7)); return;
    case 8: case 14: { uint32_t uv = u32(p, 4); v.u = uv16f(uv >> 16); v.v = uv16f(uv & 0xFFFF); intensity(f32(p, 6), f32(p, 7)); return; }
    }
    unpack_argb(base, v.base);
    unpack_argb(offs, v.offs);
}

static bool cull_tri(uint32_t isp, const GVert& a, const GVert& b, const GVert& c, bool flip) {
    const int mode = (isp >> 27) & 3;
    if (mode < 2) return false;
    float det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (flip) det = -det;
    return mode == 2 ? det < 0 : det > 0;
}

static void emit_strip(const PolyState& ps, std::vector<GVert>& strip) {
    if (strip.size() < 3) { strip.clear(); return; }
    if (g_batches.empty() || g_batches.back().isp != ps.isp || g_batches.back().tsp != ps.tsp ||
        g_batches.back().tcw != ps.tcw || g_batches.back().list != ps.list || g_batches.back().shadow != ((ps.pcw & 0x80) != 0))
        g_batches.push_back({ps.isp, ps.tsp, ps.tcw, ps.list, (uint32_t)g_verts.size(), 0, (ps.pcw & 0x80) != 0});
    Batch& b = g_batches.back();
    const bool gouraud = ps.isp & (1u << 23);
    for (size_t i = 2; i < strip.size(); ++i) {
        GVert t[3] = {strip[i - 2], strip[i - 1], strip[i]};
        const bool odd = i & 1;
        if (cull_tri(ps.isp, t[0], t[1], t[2], odd)) continue;
        if (!gouraud) {   // flat: colour of the last vertex
            for (int k = 0; k < 2; ++k) { std::memcpy(t[k].base, t[2].base, 4); std::memcpy(t[k].offs, t[2].offs, 4); }
        }
        // --widescreen: 2D layers arrive in 4:3 screen coordinates and are
        // centred (pillarboxed). Full-screen 2D layers (fades, pause dimming)
        // are stretched to cover the whole 16:9 frame.
        float ov = 0.0f;
        if (g_widescreen && is_overlay_tri(t[0], t[1], t[2])) {
            const float mn = std::min(t[0].x, std::min(t[1].x, t[2].x)), mx = std::max(t[0].x, std::max(t[1].x, t[2].x));
            const float yn = std::min(t[0].y, std::min(t[1].y, t[2].y)), yx = std::max(t[0].y, std::max(t[1].y, t[2].y));
            if (mn <= 0.5f && mx >= 639.5f && yn <= 0.5f && yx >= 479.5f) ov = 1.0f;
        }
        t[0].overlay2d = t[1].overlay2d = t[2].overlay2d = ov;
        g_verts.insert(g_verts.end(), t, t + 3);
        b.count += 3;
    }
    strip.clear();
}

// --widescreen: screen-space backdrops (the stadium sky) are sprites sized to
// overfill the 4:3 view and scrolled with the camera. Extend such a sprite to
// the edges of the wide view, carrying the texture mapping along, so the extra
// width shows more of the (repeating) panorama instead of the clear colour.
static void widen_backdrop_sprite(const PolyState& ps, GVert q[4]) {
    if ((ps.tsp >> 16) & 1) return;                                   // U clamped: nothing more to show
    float mnx = q[0].x, mxx = q[0].x, mny = q[0].y, mxy = q[0].y;
    for (int i = 1; i < 4; ++i) { mnx = std::min(mnx, q[i].x); mxx = std::max(mxx, q[i].x); mny = std::min(mny, q[i].y); mxy = std::max(mxy, q[i].y); }
    if (!(mnx <= 0.5f && mxx >= 639.5f && mny <= 0.5f && mxy >= 479.5f)) return;   // not a full-view backdrop
    const float x0 = -(g_wideVisW - 640.0f) * 0.5f, x1 = x0 + g_wideVisW;
    if (mnx <= x0 && mxx >= x1) return;                               // already covers the wide view
    // affine (x, y) -> (u, v) through A, B, C
    const float e1x = q[1].x - q[0].x, e1y = q[1].y - q[0].y, e2x = q[2].x - q[0].x, e2y = q[2].y - q[0].y;
    const float det = e1x * e2y - e2x * e1y;
    if (std::fabs(det) < 1e-6f) return;
    auto remap = [&](GVert& v, float nx) {
        const float dx = nx - q[0].x, dy = v.y - q[0].y;
        const float a = (dx * e2y - e2x * dy) / det, b = (e1x * dy - dx * e1y) / det;
        v.u = q[0].u + a * (q[1].u - q[0].u) + b * (q[2].u - q[0].u);
        v.v = q[0].v + a * (q[1].v - q[0].v) + b * (q[2].v - q[0].v);
        v.x = nx;
    };
    GVert r[4] = {q[0], q[1], q[2], q[3]};
    for (int i = 0; i < 4; ++i) {
        if (q[i].x == mnx && mnx > x0) remap(r[i], x0);
        else if (q[i].x == mxx && mxx < x1) remap(r[i], x1);
    }
    for (int i = 0; i < 4; ++i) q[i] = r[i];
}

static void emit_sprite(const PolyState& ps, const uint8_t* p, uint32_t baseCol, uint32_t offsCol) {
    GVert q[4];
    const float ax = f32(p, 1), ay = f32(p, 2), az = f32(p, 3), bx = f32(p, 4), by = f32(p, 5), bz = f32(p, 6);
    const float cx = f32(p, 7), cy = f32(p, 8), cz = f32(p, 9), dx = f32(p, 10), dy = f32(p, 11);
    const uint32_t auv = u32(p, 13), buv = u32(p, 14), cuv = u32(p, 15);
    // D's depth/uv follow from the parallelogram A,B,C.
    q[0] = {ax, ay, az, uv16f(auv >> 16), uv16f(auv & 0xFFFF), {}, {}};
    q[1] = {bx, by, bz, uv16f(buv >> 16), uv16f(buv & 0xFFFF), {}, {}};
    q[2] = {cx, cy, cz, uv16f(cuv >> 16), uv16f(cuv & 0xFFFF), {}, {}};
    q[3] = {dx, dy, az + cz - bz, q[0].u + q[2].u - q[1].u, q[0].v + q[2].v - q[1].v, {}, {}};
    for (auto& v : q) { unpack_argb(baseCol, v.base); unpack_argb(offsCol, v.offs); }
    if (g_widescreen) widen_backdrop_sprite(ps, q);
    std::vector<GVert> s = {q[0], q[1], q[3], q[2]};
    PolyState st = ps; st.isp |= 1u << 23;
    emit_strip(st, s);
}

// PVR auto-sort: translucent triangles are composited back to front by depth.
static void sort_translucent() {
    struct Tri { float key; uint32_t v; uint32_t batch; };
    std::vector<Tri> tris;
    std::vector<Batch> keep;
    for (uint32_t bi = 0; bi < g_batches.size(); ++bi) {
        const Batch& b = g_batches[bi];
        if (b.list != 2) { keep.push_back(b); continue; }
        for (uint32_t t = 0; t < b.count; t += 3) {
            const GVert* v = &g_verts[b.first + t];
            tris.push_back({std::max(v[0].z, std::max(v[1].z, v[2].z)), b.first + t, bi});
        }
    }
    if (tris.empty()) return;
    std::stable_sort(tris.begin(), tris.end(), [](const Tri& a, const Tri& b) { return a.key < b.key; });
    const std::vector<Batch> old = g_batches;
    g_batches = keep;
    for (const Tri& t : tris) {
        const Batch& ob = old[t.batch];
        if (g_batches.empty() || g_batches.back().list != 2 || g_batches.back().isp != ob.isp || g_batches.back().tsp != ob.tsp ||
            g_batches.back().tcw != ob.tcw)
            g_batches.push_back({ob.isp, ob.tsp, ob.tcw, 2, (uint32_t)g_verts.size(), 0});
        GVert tri[3] = {g_verts[t.v], g_verts[t.v + 1], g_verts[t.v + 2]};
        g_verts.insert(g_verts.end(), tri, tri + 3);
        g_batches.back().count += 3;
    }
}

static void parse_ta(const std::vector<uint8_t>& d) {
    g_verts.clear(); g_batches.clear(); g_modTris.clear();
    PolyState ps;
    int list = -1;
    std::vector<GVert> strip;
    uint32_t spriteBase = 0xFFFFFFFF, spriteOffs = 0;
    bool isSprite = false;
    for (size_t o = 0; o + 32 <= d.size();) {
        const uint8_t* p = &d[o];
        const uint32_t pcw = u32(p, 0);
        const int type = pcw >> 29;
        switch (type) {
        case 0: emit_strip(ps, strip); list = -1; o += 32; break;
        case 1: case 2: o += 32; break;
        case 4: case 5: {
            emit_strip(ps, strip);
            if (list < 0) list = (pcw >> 24) & 7;
            ps.list = list; ps.pcw = pcw;
            ps.isp = u32(p, 1); ps.tsp = u32(p, 2); ps.tcw = u32(p, 3);
            isSprite = type == 5;
            // Mirror the obj-control bits into the ISP word (the TA does this).
            ps.isp = (ps.isp & 0xFC1FFFFF) | ((pcw & 8) ? 1u << 25 : 0) | ((pcw & 4) ? 1u << 24 : 0) |
                     ((pcw & 2) ? 1u << 23 : 0) | ((pcw & 1) ? 1u << 22 : 0);
            if (isSprite) {
                spriteBase = u32(p, 4); spriteOffs = u32(p, 5);
                ps.vtype = 15;
                o += 32;
                break;
            }
            ps.vtype = vertex_type(pcw, list);
            const bool vol = pcw & 0x40, offset = pcw & 4;
            const int col = (pcw >> 4) & 3;
            bool big = false;
            if (list != 1 && list != 3) {
                if (!vol && col == 2) {
                    if (offset) { big = true; for (int k = 0; k < 4; ++k) { ps.face[k] = f32(p + 32, k); ps.faceOffs[k] = f32(p + 32, 4 + k); } }
                    else for (int k = 0; k < 4; ++k) ps.face[k] = f32(p, 4 + k);
                } else if (vol && col == 2) {
                    big = true; for (int k = 0; k < 4; ++k) ps.face[k] = f32(p + 32, k);
                }
            }
            o += big ? 64 : 32;
            break;
        }
        case 7: {
            const bool mod = list == 1 || list == 3;
            const bool v64 = mod || isSprite || ps.vtype == 5 || ps.vtype == 6 || (ps.vtype >= 11 && ps.vtype <= 14);
            if (o + (v64 ? 64 : 32) > d.size()) { o = d.size(); break; }
            if (mod) {                                           // modifier volume triangle
                if (list == 1) {
                    GVert t[3] = {};
                    t[0].x = f32(p, 1); t[0].y = f32(p, 2); t[0].z = f32(p, 3);
                    t[1].x = f32(p, 4); t[1].y = f32(p, 5); t[1].z = f32(p, 6);
                    t[2].x = f32(p, 7); t[2].y = f32(p + 32, 0); t[2].z = f32(p + 32, 1);
                    g_modTris.insert(g_modTris.end(), t, t + 3);
                }
                o += 64; break;
            }
            if (isSprite) { emit_sprite(ps, p, spriteBase, spriteOffs); o += 64; break; }
            GVert v; decode_vertex(ps, p, v);
            strip.push_back(v);
            if (pcw & (1u << 28)) emit_strip(ps, strip);
            o += v64 ? 64 : 32;
            break;
        }
        default: o += 32;
        }
    }
    emit_strip(ps, strip);
}

// ---------------------------------------------------------------------------
// textures
uint64_t g_texUploads = 0;   // diagnostics: textures decoded + uploaded
extern uint64_t g_texEpoch;   // src/hw/mem.cpp: bumped on VRAM / palette writes
struct TexEntry { GLuint id = 0; uint64_t gen = 0; int w = 0, h = 0; uint32_t palHash = 0; uint64_t lastUse = 0; uint64_t epoch = 0; };
static std::unordered_map<uint64_t, TexEntry> g_tex;

// Morton (twiddled) order: bit i of y -> bit 2i, bit i of x -> bit 2i+1.
// Coordinates are < 1024, so one 1024-entry bit-spreading table covers both.
static const struct TwiddleLut {
    uint32_t spread[1024];
    TwiddleLut() {
        for (uint32_t v = 0; v < 1024; ++v) {
            uint32_t r = 0;
            for (int i = 0; i < 10; ++i) r |= ((v >> i) & 1) << (2 * i);
            spread[v] = r;
        }
    }
} kTw;
static inline uint32_t twiddle(uint32_t x, uint32_t y) { return kTw.spread[y & 1023] | (kTw.spread[x & 1023] << 1); }
static inline uint32_t c1555(uint16_t c) {
    uint32_t r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31, a = (c & 0x8000) ? 255 : 0;
    return (a << 24) | ((b << 3 | b >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (r << 3 | r >> 2);
}
static inline uint32_t c565(uint16_t c) {
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return 0xFF000000u | ((b << 3 | b >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (r << 3 | r >> 2);
}
static inline uint32_t c4444(uint16_t c) {
    uint32_t a = (c >> 12) & 15, r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
    return (a * 17u) << 24 | (b * 17u) << 16 | (g * 17u) << 8 | (r * 17u);
}
static uint32_t conv16(uint16_t c, int fmt) {
    switch (fmt) { case 0: return c1555(c); case 1: return c565(c); case 2: return c4444(c); default: return c565(c); }
}
static uint32_t pal_entry(uint32_t idx) {
    const uint32_t* regs = pvr_regs();
    const uint32_t v = regs[(0x1000 >> 2) + (idx & 1023)];
    switch (regs[0x108 >> 2] & 3) {
    case 0: return c1555((uint16_t)v);
    case 1: return c565((uint16_t)v);
    case 2: return c4444((uint16_t)v);
    default: return (v & 0xFF00FF00u) | ((v >> 16) & 0xFF) | ((v & 0xFF) << 16);
    }
}
static uint32_t yuv_to_rgb(int y, int u, int v) {
    float R = y + 1.375f * (v - 128), G = y - 0.6875f * (v - 128) - 0.34375f * (u - 128), B = y + 1.71875f * (u - 128);
    auto cl = [](float f) { return (uint32_t)(f < 0 ? 0 : f > 255 ? 255 : f); };
    return 0xFF000000u | cl(B) << 16 | cl(G) << 8 | cl(R);
}

static uint16_t vr16(uint32_t a) { uint16_t v; std::memcpy(&v, g_vram + (a & (kVramSize - 2)), 2); return v; }
static uint8_t vr8(uint32_t a) { return g_vram[a & (kVramSize - 1)]; }

static void decode_texture(uint32_t tcw, uint32_t tsp, std::vector<uint32_t>& out, int& w, int& h) {
    w = 8 << ((tsp >> 3) & 7); h = 8 << (tsp & 7);
    const bool mip = tcw & (1u << 31), vq = tcw & (1u << 30), scan = tcw & (1u << 26), stride = tcw & (1u << 25);
    const int fmt = (tcw >> 27) & 7;
    uint32_t addr = (tcw & 0x1FFFFF) << 3;
    if (mip) h = w;
    out.assign((size_t)w * h, 0xFFFF00FF);
    static const uint32_t MipPoint[11] = {0x3, 0x4, 0x8, 0x18, 0x58, 0x158, 0x558, 0x1558, 0x5558, 0x15558, 0x55558};
    static const uint32_t VQMip[11] = {0x0, 0x1, 0x2, 0x6, 0x16, 0x56, 0x156, 0x556, 0x1556, 0x5556, 0x15556};
    int lw = 0; while ((1 << lw) < w) ++lw;
    const uint32_t minDim = std::min(w, h);
    int lm = 0; while ((1u << lm) < minDim) ++lm;          // sizes are powers of two
    const uint32_t mmask = minDim - 1, blockShift = 2 * lm;
    auto tw = [&](uint32_t x, uint32_t y) {   // twiddled index for non-square textures
        if (w <= h) return ((y >> lm) << blockShift) + twiddle(x, y & mmask);
        return ((x >> lm) << blockShift) + twiddle(x & mmask, y);
    };
    if (fmt == 5 || fmt == 6) {   // palettised
        const uint32_t sel = (tcw >> 21) & 0x3F;
        if (mip) addr += fmt == 5 ? MipPoint[lw] / 2 : MipPoint[lw];
        // convert the 16 or 256 palette entries this texture uses once
        const uint32_t base = fmt == 5 ? sel << 4 : (sel >> 4) << 8, count = fmt == 5 ? 16 : 256;
        uint32_t pal[256];
        for (uint32_t k = 0; k < count; ++k) pal[k] = pal_entry(base + k);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t i = tw(x, y);
                uint32_t k;
                if (fmt == 5) { const uint8_t b = vr8(addr + i / 2); k = (i & 1) ? b >> 4 : b & 15; }
                else k = vr8(addr + i);
                out[(size_t)y * w + x] = pal[k];
            }
        return;
    }
    if (vq) {
        const uint32_t book = addr;
        uint32_t idxBase = addr + 2048 + (mip ? VQMip[lw] : 0);
        for (int y = 0; y < h; y += 2)
            for (int x = 0; x < w; x += 2) {
                const uint8_t code = vr8(idxBase + tw(x / 2, y / 2));
                for (int k = 0; k < 4; ++k) {
                    const uint16_t c = vr16(book + code * 8 + k * 2);
                    const int dx = (k >> 1) & 1, dy = k & 1;
                    uint32_t rgba = fmt == 3 ? 0xFF808080u : conv16(c, fmt);
                    out[(size_t)(y + dy) * w + x + dx] = rgba;
                }
            }
        return;
    }
    if (mip) addr += MipPoint[lw] * 2;
    if (scan) {
        int pitch = w;
        if (stride) pitch = (pvr_regs()[0xE4 >> 2] & 31) * 32;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; x += 2) {
                const uint32_t a = addr + ((uint32_t)y * pitch + x) * 2;
                if (fmt == 3) {
                    const uint16_t p0 = vr16(a), p1 = vr16(a + 2);
                    const int u = p0 & 0xFF, y0 = p0 >> 8, v = p1 & 0xFF, y1 = p1 >> 8;
                    out[(size_t)y * w + x] = yuv_to_rgb(y0, u, v);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = yuv_to_rgb(y1, u, v);
                } else {
                    out[(size_t)y * w + x] = conv16(vr16(a), fmt);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = conv16(vr16(a + 2), fmt);
                }
            }
        return;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t i = tw(x, y);
            if (fmt == 3) {
                // twiddled YUV: texel pairs are horizontally adjacent 2x1 blocks
                const uint32_t pi = tw(x & ~1, y);
                const uint16_t p0 = vr16(addr + pi * 2), p1 = vr16(addr + (pi + 2) * 2);
                const int u = p0 & 0xFF, v = p1 & 0xFF, yy = (x & 1) ? p1 >> 8 : p0 >> 8;
                out[(size_t)y * w + x] = yuv_to_rgb(yy, u, v);
            } else {
                out[(size_t)y * w + x] = conv16(vr16(addr + i * 2), fmt);
            }
        }
}

static uint64_t tex_gen(uint32_t tcw, uint32_t tsp) {
    const int w = 8 << ((tsp >> 3) & 7), h = 8 << (tsp & 7);
    const uint32_t addr = (tcw & 0x1FFFFF) << 3;
    uint32_t bytes = (uint32_t)w * h * 2 * ((tcw & (1u << 31)) ? 2 : 1) + 4096;
    if (bytes > kVramSize) bytes = kVramSize;
    uint64_t g = 0;
    for (uint32_t p = addr / 4096; p <= (addr + bytes) / 4096 && p < kVramSize / 4096; ++p) g = g * 31 + g_vramPageGen[p];
    return g;
}
static uint32_t pal_hash(uint32_t tcw) {
    const int fmt = (tcw >> 27) & 7;
    if (fmt != 5 && fmt != 6) return 0;
    const uint32_t* regs = pvr_regs();
    const uint32_t sel = (tcw >> 21) & 0x3F;
    const uint32_t start = fmt == 5 ? sel << 4 : (sel >> 4) << 8, n = fmt == 5 ? 16 : 256;
    uint32_t h = 2166136261u ^ (regs[0x108 >> 2] & 3);
    for (uint32_t i = 0; i < n; ++i) h = (h ^ regs[(0x1000 >> 2) + ((start + i) & 1023)]) * 16777619u;
    return h;
}

bool png_write_rgba(const std::string& path, const uint32_t* px, int w, int h);
bool png_read_rgba(const std::string& path, std::vector<uint32_t>& out, int& w, int& h);
std::string g_texPack, g_texDumpDir;
bool g_texDump = false;
static std::unordered_set<uint64_t> g_texReplace;
void texture_pack_init(const std::string& pack, bool dump) {
    g_texPack = pack; g_texDump = dump; g_texDumpDir = pack + "/dump";
    namespace fs = std::filesystem;
    std::error_code ec;
    if (dump) fs::create_directories(g_texDumpDir, ec);
    for (auto& f : fs::directory_iterator(pack, ec)) {
        const std::string n = f.path().filename().string();
        if (n.size() == 20 && n.substr(16) == ".png") g_texReplace.insert(std::stoull(n.substr(0, 16), nullptr, 16));
    }
    if (!g_texReplace.empty()) LOGI("texture pack: %zu replacement textures from %s", g_texReplace.size(), pack.c_str());
}

static GLuint get_texture(uint32_t tcw, uint32_t tsp) {
    const uint64_t key = ((uint64_t)tcw << 32) | (tsp & 0x3F);
    TexEntry& e = g_tex[key];
    if (e.id && e.epoch == g_texEpoch) return e.id;
    const uint64_t gen = tex_gen(tcw, tsp);
    const uint32_t ph = pal_hash(tcw);
    if (e.id && e.gen == gen && e.palHash == ph) { e.epoch = g_texEpoch; return e.id; }
    ++g_texUploads;
    std::vector<uint32_t> px; int w, h;
    decode_texture(tcw, tsp, px, w, h);
    // Texture packs: every texture has a content hash; <pack>/<hash>.png replaces it
    // (any resolution), and dump mode writes the originals out as PNG.
    uint64_t hsh = 1469598103934665603ull ^ ((uint64_t)w << 32 | (uint32_t)h);
    for (uint32_t c : px) { hsh ^= c; hsh *= 1099511628211ull; }
    char hname[32]; std::snprintf(hname, sizeof hname, "%016llx.png", (unsigned long long)hsh);
    if (g_texDump && !g_texPack.empty()) {
        std::string path = g_texDumpDir + "/" + hname;
        if (FILE* t = std::fopen(path.c_str(), "rb")) std::fclose(t); else png_write_rgba(path, px.data(), w, h);
    }
    if (g_texReplace.count(hsh)) {
        std::vector<uint32_t> rp; int rw, rh;
        if (png_read_rgba(g_texPack + "/" + hname, rp, rw, rh)) { px.swap(rp); w = rw; h = rh; }
    }
    // Immutable storage, allocated once per size: a texture re-uploaded with
    // the same dimensions (the common case) only has its contents replaced.
    if (e.id && (e.w != w || e.h != h)) { glDeleteTextures(1, &e.id); e.id = 0; }
    if (!e.id) {
        glGenTextures(1, &e.id);
        glBindTexture(GL_TEXTURE_2D, e.id);
        int levels = 1;
        if (g_aniso) while ((std::max(w, h) >> levels) > 0) ++levels;
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h);
    } else {
        glBindTexture(GL_TEXTURE_2D, e.id);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (g_aniso) glGenerateMipmap(GL_TEXTURE_2D);
    e.gen = gen; e.palHash = ph; e.w = w; e.h = h; e.epoch = g_texEpoch;
    return e.id;
}

// ---------------------------------------------------------------------------
// GL objects
static GLuint g_prog = 0, g_vao = 0, g_vbo = 0, g_fbo = 0, g_fbTex = 0, g_fbDepth = 0;
// Enhancements over the original hardware (configurable from the frontend).
static GLuint g_msFbo = 0, g_msColor = 0, g_msDepth = 0;
static GLuint draw_fbo() { return g_msFbo ? g_msFbo : g_fbo; }
static GLint u_xoff, u_2dfix;
static GLint u_fogTab, u_fogMode, u_fogDensity, u_fogColRam, u_fogColVert;
static GLuint g_fogTex = 0;
static GLint u_tex, u_texEnable, u_shad, u_useAlpha, u_ignTexA, u_offset, u_alphaTest, u_alphaRef, u_scale;
int g_renderW = 640 * 2, g_renderH = 480 * 2;   // overridden by --scale

static const char* kVS = R"(#version 330 core
layout(location=0) in vec3 aPos; layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aBase; layout(location=3) in vec4 aOffs; layout(location=4) in float aOverlay;
uniform vec2 uScale; uniform float uXOff; uniform vec2 u2DFix;
out vec2 vUV; out vec4 vBase; out vec4 vOffs; noperspective out float vZ;
void main(){
  float w = 1.0 / max(aPos.z, 1e-9);
  // full-screen 2D layer under --widescreen: stretch 0..640 across the frame
  float x = aOverlay > 0.5 ? 320.0 + (aPos.x - 320.0) / u2DFix.y : aPos.x;
  vec2 ndc = vec2((x + uXOff) * uScale.x - 1.0, 1.0 - aPos.y * uScale.y);
  gl_Position = vec4(ndc * w, 0.0, w);
  vUV = aUV; vBase = aBase; vOffs = aOffs; vZ = aPos.z;
})";
static const char* kFS = R"(#version 330 core
in vec2 vUV; in vec4 vBase; in vec4 vOffs; noperspective in float vZ;
uniform sampler2D uTex; uniform int uTexEnable, uShad, uUseAlpha, uIgnTexA, uOffset, uAlphaTest; uniform float uAlphaRef;
uniform sampler2D uFogTab; uniform int uFogMode; uniform float uFogDensity; uniform vec3 uFogColRam, uFogColVert;
float fog_table(float invw) {
  float z = clamp(invw * uFogDensity, 1.0, 255.9999);
  float e = floor(log2(z));
  float m = z * 16.0 / exp2(e) - 16.0;
  float idx = floor(m) + e * 16.0;
  vec2 ent = texelFetch(uFogTab, ivec2(int(idx), 0), 0).rg;   // r = entry hi byte, g = lo byte
  return mix(ent.r, ent.g, fract(m));
}
out vec4 oColor;
void main(){
  vec4 base = vBase; if (uUseAlpha == 0) base.a = 1.0;
  vec4 c = base;
  if (uTexEnable != 0) {
    vec4 t = texture(uTex, vUV); if (uIgnTexA != 0) t.a = 1.0;
    if (uShad == 0) c = t;
    else if (uShad == 1) c = vec4(t.rgb * base.rgb, t.a);
    else if (uShad == 2) c = vec4(mix(base.rgb, t.rgb, t.a), base.a);
    else c = t * base;
    if (uOffset != 0) c.rgb += vOffs.rgb;
  }
  if (uAlphaTest != 0 && c.a < uAlphaRef) discard;
  if (uFogMode == 0) { float f = fog_table(vZ); c.rgb = mix(c.rgb, uFogColRam, f); }
  else if (uFogMode == 1) { c.rgb = mix(c.rgb, uFogColVert, vOffs.a); }
  else if (uFogMode == 3) { c = vec4(uFogColRam, fog_table(vZ)); }
  oColor = clamp(c, 0.0, 1.0);
  gl_FragDepth = clamp(log2(max(vZ, 1e-12)) / 80.0 + 0.5, 0.0, 1.0);
})";

static GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); std::fprintf(stderr, "shader: %s\n", log); }
    return s;
}

static void init_samplers();
void renderer_init() {
    g_prog = glCreateProgram();
    glAttachShader(g_prog, compile(GL_VERTEX_SHADER, kVS));
    glAttachShader(g_prog, compile(GL_FRAGMENT_SHADER, kFS));
    glLinkProgram(g_prog);
    GLint ok; glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(g_prog, sizeof log, nullptr, log); std::fprintf(stderr, "link: %s\n", log); }
    u_tex = glGetUniformLocation(g_prog, "uTex"); u_texEnable = glGetUniformLocation(g_prog, "uTexEnable");
    u_shad = glGetUniformLocation(g_prog, "uShad"); u_useAlpha = glGetUniformLocation(g_prog, "uUseAlpha");
    u_ignTexA = glGetUniformLocation(g_prog, "uIgnTexA"); u_offset = glGetUniformLocation(g_prog, "uOffset");
    u_alphaTest = glGetUniformLocation(g_prog, "uAlphaTest"); u_alphaRef = glGetUniformLocation(g_prog, "uAlphaRef");
    u_scale = glGetUniformLocation(g_prog, "uScale");
    u_xoff = glGetUniformLocation(g_prog, "uXOff");
    u_2dfix = glGetUniformLocation(g_prog, "u2DFix");
    u_fogTab = glGetUniformLocation(g_prog, "uFogTab"); u_fogMode = glGetUniformLocation(g_prog, "uFogMode");
    u_fogDensity = glGetUniformLocation(g_prog, "uFogDensity"); u_fogColRam = glGetUniformLocation(g_prog, "uFogColRam");
    u_fogColVert = glGetUniformLocation(g_prog, "uFogColVert");
    glGenTextures(1, &g_fogTex);
    glGenVertexArrays(1, &g_vao); glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vbo); glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)12);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (void*)20);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (void*)24);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)28);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(i);
    glGenFramebuffers(1, &g_fbo); glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glGenTextures(1, &g_fbTex); glBindTexture(GL_TEXTURE_2D, g_fbTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_renderW, g_renderH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_fbTex, 0);
    glGenRenderbuffers(1, &g_fbDepth); glBindRenderbuffer(GL_RENDERBUFFER, g_fbDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, g_renderW, g_renderH);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_fbDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) std::fprintf(stderr, "FBO incomplete\n");
    if (g_msaa > 1) {   // multisampled target, resolved into g_fbo after each frame
        GLint maxS = 0; glGetIntegerv(GL_MAX_SAMPLES, &maxS);
        const int samples = std::min(g_msaa, (int)maxS);
        glGenFramebuffers(1, &g_msFbo); glBindFramebuffer(GL_FRAMEBUFFER, g_msFbo);
        glGenRenderbuffers(1, &g_msColor); glBindRenderbuffer(GL_RENDERBUFFER, g_msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, g_renderW, g_renderH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_msColor);
        glGenRenderbuffers(1, &g_msDepth); glBindRenderbuffer(GL_RENDERBUFFER, g_msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, g_renderW, g_renderH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_msDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { std::fprintf(stderr, "MSAA FBO incomplete, disabled\n"); g_msFbo = 0; }
        else LOGI("renderer: %dx%d, %dx MSAA on %s", g_renderW, g_renderH, samples, (const char*)glGetString(GL_RENDERER));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    init_samplers();
}

GLuint renderer_fbo() { return g_fbo; }

static const GLenum kDepthFunc[8] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
static GLenum blend_factor(int instr, bool src) {
    switch (instr) {
    case 0: return GL_ZERO;
    case 1: return GL_ONE;
    case 2: return src ? GL_DST_COLOR : GL_SRC_COLOR;
    case 3: return src ? GL_ONE_MINUS_DST_COLOR : GL_ONE_MINUS_SRC_COLOR;
    case 4: return GL_SRC_ALPHA;
    case 5: return GL_ONE_MINUS_SRC_ALPHA;
    case 6: return GL_DST_ALPHA;
    default: return GL_ONE_MINUS_DST_ALPHA;
    }
}

// Texture sampling state as sampler objects: [filtered][wrap S][wrap T],
// wrap 0 = clamp, 1 = mirrored repeat, 2 = repeat (one bind per batch instead
// of re-specifying five texture parameters).
static GLuint g_samplers[2][3][3];
static void init_samplers() {
    static const GLenum wrap[3] = {GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, GL_REPEAT};
    for (int f = 0; f < 2; ++f)
        for (int s = 0; s < 3; ++s)
            for (int t = 0; t < 3; ++t) {
                GLuint& id = g_samplers[f][s][t];
                glGenSamplers(1, &id);
                glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER, f ? (g_aniso ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR) : GL_NEAREST);
                glSamplerParameterf(id, 0x84FE /*MAX_ANISOTROPY*/, (f && g_aniso) ? 16.0f : 1.0f);
                glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, f ? GL_LINEAR : GL_NEAREST);
                glSamplerParameteri(id, GL_TEXTURE_WRAP_S, wrap[s]);
                glSamplerParameteri(id, GL_TEXTURE_WRAP_T, wrap[t]);
            }
}

// Redundant-state filter for the batch loop (values start unknown).
struct GlState {
    GLenum depthFn = 0; int depthMk = -1, stencilMode = -1, blendOn = -1; GLenum bs = 0, bd = 0;
    int uni[7] = {-1, -1, -1, -1, -1, -1, -1}; float aref = -1.0f; GLuint tex = 0, smp = 0;
    void depthFunc(GLenum f) { if (f != depthFn) { glDepthFunc(f); depthFn = f; } }
    void depthMask(GLboolean m) { if (m != depthMk) { glDepthMask(m); depthMk = m; } }
    void stencil(int mode) {   // 0: translucent (no writes), 1: receiver bit cleared, 2: receiver bit set
        if (mode == stencilMode) return;
        stencilMode = mode;
        if (mode) { glStencilMask(0x02); glStencilFunc(GL_ALWAYS, mode == 2 ? 0x02 : 0x00, 0xFF); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); }
        else { glStencilMask(0); glStencilFunc(GL_ALWAYS, 0, 0); }
    }
    void blend(GLenum s, GLenum d) {
        if (blendOn != 1) { glEnable(GL_BLEND); blendOn = 1; }
        if (s != bs || d != bd) { glBlendFunc(s, d); bs = s; bd = d; }
    }
    void noBlend() { if (blendOn != 0) { glDisable(GL_BLEND); blendOn = 0; } }
    void uniform(int slot, GLint loc, int v) { if (uni[slot] != v) { glUniform1i(loc, v); uni[slot] = v; } }
    void alphaRef(float v) { if (v != aref) { glUniform1f(u_alphaRef, v); aref = v; } }
    void texture(GLuint id) { if (id != tex) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, id); tex = id; } }
    void sampler(GLuint id) { if (id != smp) { glBindSampler(0, id); smp = id; } }
};

uint64_t g_renderedFrames = 0;
uint32_t g_lastDrawnTris = 0;

uint64_t g_renderUs = 0;   // diagnostics: host time spent converting + drawing frames
void pvr_start_render() {
    const auto rs0 = std::chrono::steady_clock::now();
    struct RenderTimer { std::chrono::steady_clock::time_point t; ~RenderTimer() { g_renderUs += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count(); } } renderTimer{rs0};
    const uint32_t paramBase = pvr_reg(0x005F8020);
    TaContext* ctx = ta_find_context(paramBase);
    if (!ctx) return;
    parse_ta(ctx->data);
    if (!(pvr_reg(0x005F8098) & 1)) sort_translucent();   // ISP_FEED_CFG presort bit clear -> auto-sort

    glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo());
    glViewport(0, 0, g_renderW, g_renderH);
    // Background: use the colour of the background plane's first vertex.
    {
        const uint32_t tag = pvr_reg(0x005F808C);
        const uint32_t addr = (paramBase & 0xF00000) + ((tag >> 3) & 0x1FFFFF) * 4;
        const int skip = (tag >> 24) & 7;
        uint32_t isp; std::memcpy(&isp, g_vram + vram32_to_64(addr), 4);
        const bool tex = isp & (1u << 25), uv16 = isp & (1u << 22);
        uint32_t colAddr = addr + 12 + 12 + (tex ? (uv16 ? 4 : 8) : 0);
        uint32_t col; std::memcpy(&col, g_vram + vram32_to_64(colAddr), 4);
        (void)skip;
        uint8_t c[4]; unpack_argb(col, c);
        glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, 1.f);
    }
    glClearDepth(0.0);
    glDepthMask(GL_TRUE);
    glClearStencil(0);
    glStencilMask(0xFF);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glUseProgram(g_prog);
    glUniform1i(u_tex, 0);
    {   // fog unit state
        uint8_t tab[128 * 4];
        for (int i = 0; i < 128; ++i) {
            const uint32_t e = pvr_reg(0x005F8200 + i * 4);
            tab[i * 4] = (e >> 8) & 0xFF; tab[i * 4 + 1] = e & 0xFF; tab[i * 4 + 2] = 0; tab[i * 4 + 3] = 255;
        }
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_fogTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 128, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, tab);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(u_fogTab, 1);
        const uint32_t dens = pvr_reg(0x005F80B8);
        glUniform1f(u_fogDensity, (float)(((dens >> 8) & 0xFF) / 128.0 * std::ldexp(1.0, (int8_t)(dens & 0xFF))));
        const uint32_t cr = pvr_reg(0x005F80B0), cv = pvr_reg(0x005F80B4);
        glUniform3f(u_fogColRam, ((cr >> 16) & 0xFF) / 255.f, ((cr >> 8) & 0xFF) / 255.f, (cr & 0xFF) / 255.f);
        glUniform3f(u_fogColVert, ((cv >> 16) & 0xFF) / 255.f, ((cv >> 8) & 0xFF) / 255.f, (cv & 0xFF) / 255.f);
    }
    // Widescreen: the visible window extends past the game's 640-wide screen on
    // both sides (geometry the game submits beyond x=0..640 becomes visible).
    const float visW = 480.0f * (float)g_renderW / (float)g_renderH;
    glUniform2f(u_scale, 2.0f / visW, 2.0f / 480.0f);
    glUniform1f(u_xoff, (visW - 640.0f) * 0.5f);
    extern bool g_widescreen; extern float g_wideVisW;
    if (g_widescreen) glUniform2f(u_2dfix, -(g_wideVisW - 640.0f) * 0.5f, 640.0f / g_wideVisW);
    else glUniform2f(u_2dfix, 0.0f, 1.0f);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);   // filled once below, after the extra geometry is appended
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    const float alphaRef = (pvr_reg(0x005F811C) & 0xFF) / 255.0f;
    // Draw order: opaque, punch-through, translucent (submission order within each).
    const int order[3] = {0, 4, 2};
    uint32_t tris = 0;
    // append modifier-volume triangles and a full-screen quad to the vertex buffer
    const uint32_t modFirst = (uint32_t)g_verts.size();
    g_verts.insert(g_verts.end(), g_modTris.begin(), g_modTris.end());
    const uint32_t quadFirst = (uint32_t)g_verts.size();
    {
        GVert q[6] = {};
        const float xy[6][2] = {{-1000, -1000}, {2000, -1000}, {-1000, 2000}, {2000, -1000}, {2000, 2000}, {-1000, 2000}};
        for (int i = 0; i < 6; ++i) { q[i].x = xy[i][0]; q[i].y = xy[i][1]; q[i].z = 1.0f; }
        const uint32_t sc = pvr_reg(0x005F8074);
        const uint8_t shade = (sc & 0x100) ? (uint8_t)(sc & 0xFF) : 128;
        for (auto& v : q) { v.base[0] = v.base[1] = v.base[2] = shade; v.base[3] = 255; }
        g_verts.insert(g_verts.end(), q, q + 6);
    }
    glBufferData(GL_ARRAY_BUFFER, g_verts.size() * sizeof(GVert), g_verts.data(), GL_STREAM_DRAW);
    glEnable(GL_STENCIL_TEST);
    for (int li : order) {
        if (li == 2 && !g_modTris.empty()) {
            // 1) volumes toggle stencil bit 0 where a face lies in front of the scene
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_GREATER);
            glDisable(GL_BLEND);
            glUniform1i(u_texEnable, 0); glUniform1i(u_alphaTest, 0);
            glStencilMask(0x01);
            glStencilFunc(GL_ALWAYS, 0, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
            glDrawArrays(GL_TRIANGLES, (GLint)modFirst, (GLsizei)g_modTris.size());
            // 2) darken shadow receivers inside a volume (stencil == 3)
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDisable(GL_DEPTH_TEST);
            glStencilMask(0);
            glStencilFunc(GL_EQUAL, 3, 0x03);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ZERO, GL_SRC_COLOR);
            glUniform1i(u_useAlpha, 1); glUniform1i(u_offset, 0); glUniform1i(u_fogMode, 2);
            glDrawArrays(GL_TRIANGLES, (GLint)quadFirst, 6);
            glEnable(GL_DEPTH_TEST);
            glDisable(GL_BLEND);
        }
        GlState st;   // starts "unknown": the first batch sets everything
        for (const Batch& b : g_batches) {
            if (b.list != li || b.count == 0) continue;
            const bool tex = b.isp & (1u << 25);
            // GL state is only touched when it differs from the previous batch.
            st.depthFunc(kDepthFunc[(b.isp >> 29) & 7]);
            // Translucent polygons are sorted by the PVR, not depth-buffered against each other.
            st.depthMask((li == 2 || (b.isp & (1u << 26))) ? GL_FALSE : GL_TRUE);
            st.stencil(li != 2 ? (b.shadow ? 2 : 1) : 0);   // opaque/punch-through: stencil bit 1 = shadow receiver
            if (li == 2) st.blend(blend_factor((b.tsp >> 29) & 7, true), blend_factor((b.tsp >> 26) & 7, false));
            else st.noBlend();
            st.uniform(0, u_texEnable, tex ? 1 : 0);
            st.uniform(1, u_shad, (b.tsp >> 6) & 3);
            st.uniform(2, u_useAlpha, (b.tsp >> 20) & 1);
            st.uniform(3, u_ignTexA, (b.tsp >> 19) & 1);
            st.uniform(4, u_offset, (b.isp >> 24) & 1);
            st.uniform(5, u_alphaTest, li == 4 ? 1 : 0);
            st.uniform(6, u_fogMode, (int)((b.tsp >> 22) & 3));
            st.alphaRef(alphaRef);
            if (tex) {
                st.texture(get_texture(b.tcw, b.tsp));
                const int filt = ((b.tsp >> 13) & 3) != 0;
                const int clamp = (b.tsp >> 15) & 3, flip = (b.tsp >> 17) & 3;
                const int ws = (clamp & 2) ? 0 : (flip & 2) ? 1 : 2, wt = (clamp & 1) ? 0 : (flip & 1) ? 1 : 2;
                st.sampler(g_samplers[filt][ws][wt]);
            }
            glDrawArrays(GL_TRIANGLES, (GLint)b.first, (GLsizei)b.count);
            tris += b.count / 3;
        }
    }
    glBindSampler(0, 0);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    if (g_msFbo) {   // resolve MSAA
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_msFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
        glBlitFramebuffer(0, 0, g_renderW, g_renderH, 0, 0, g_renderW, g_renderH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_lastDrawnTris = tris;
    ++g_renderedFrames;
}

void renderer_read_pixels(std::vector<uint8_t>& rgb, int& w, int& h) {
    w = g_renderW; h = g_renderH;
    rgb.resize((size_t)w * h * 3);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

}  // namespace vs2
