// TA display list -> GPU triangles: polygon/sprite/modifier-volume parameters
// of the PowerVR2 tile accelerator decoded into vertices and draw batches.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "dc.h"
#include "display_list.h"
#include "registers.h"
#include "ta.h"

namespace vs2 {

// ---------------------------------------------------------------------------
// GPU vertex + draw batches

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

std::vector<GVert> g_verts;
std::vector<Batch> g_batches;
std::vector<GVert> g_modTris;      // opaque modifier-volume triangles

// ---------------------------------------------------------------------------
// colour helpers
static inline uint8_t f2b(float f) {
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return (uint8_t)(f * 255.0f + 0.5f);
}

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

static void decode_vertex(const PolyState& ps, const uint8_t* p, GVert& v) {
    v.x = f32(p, 1);
    v.y = f32(p, 2);
    v.z = f32(p, 3);
    v.u = v.v = 0;
    uint32_t base = 0xFFFFFFFF, offs = 0;
    auto intensity = [&](float bi, float oi) {
        uint8_t b[4] = {f2b(ps.face[1] * bi), f2b(ps.face[2] * bi), f2b(ps.face[3] * bi), f2b(ps.face[0])};
        uint8_t o[4] = {f2b(ps.faceOffs[1] * oi), f2b(ps.faceOffs[2] * oi), f2b(ps.faceOffs[3] * oi),
                        f2b(ps.faceOffs[0])};
        std::memcpy(v.base, b, 4);
        std::memcpy(v.offs, o, 4);
    };
    switch (ps.vtype) {
        case 0:
        case 9: base = u32(p, 6); break;
        case 1: {
            uint8_t b[4] = {f2b(f32(p, 5)), f2b(f32(p, 6)), f2b(f32(p, 7)), f2b(f32(p, 4))};
            std::memcpy(v.base, b, 4);
            std::memset(v.offs, 0, 4);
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
            std::memcpy(v.offs, o, 4);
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
    if (strip.size() < 3) {
        strip.clear();
        return;
    }
    if (g_batches.empty() || g_batches.back().isp != ps.isp || g_batches.back().tsp != ps.tsp ||
        g_batches.back().tcw != ps.tcw || g_batches.back().list != ps.list ||
        g_batches.back().shadow != ((ps.pcw & 0x80) != 0))
        g_batches.push_back({ps.isp, ps.tsp, ps.tcw, ps.list, (uint32_t)g_verts.size(), 0, (ps.pcw & 0x80) != 0});
    Batch& b = g_batches.back();
    const bool gouraud = ps.isp & (1u << 23);
    for (size_t i = 2; i < strip.size(); ++i) {
        GVert t[3] = {strip[i - 2], strip[i - 1], strip[i]};
        const bool odd = i & 1;
        if (cull_tri(ps.isp, t[0], t[1], t[2], odd)) continue;
        if (!gouraud) {   // flat: colour of the last vertex
            for (int k = 0; k < 2; ++k) {
                std::memcpy(t[k].base, t[2].base, 4);
                std::memcpy(t[k].offs, t[2].offs, 4);
            }
        }
        // --widescreen: 2D layers arrive in 4:3 screen coordinates and are
        // centred (pillarboxed). Full-screen 2D layers (fades, pause dimming)
        // are stretched to cover the whole 16:9 frame.
        float ov = 0.0f;
        if (g_widescreen && is_overlay_tri(t[0], t[1], t[2])) {
            const float mn = std::min(t[0].x, std::min(t[1].x, t[2].x)),
                        mx = std::max(t[0].x, std::max(t[1].x, t[2].x));
            const float yn = std::min(t[0].y, std::min(t[1].y, t[2].y)),
                        yx = std::max(t[0].y, std::max(t[1].y, t[2].y));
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
    for (int i = 1; i < 4; ++i) {
        mnx = std::min(mnx, q[i].x);
        mxx = std::max(mxx, q[i].x);
        mny = std::min(mny, q[i].y);
        mxy = std::max(mxy, q[i].y);
    }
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
        if (q[i].x == mnx && mnx > x0)
            remap(r[i], x0);
        else if (q[i].x == mxx && mxx < x1)
            remap(r[i], x1);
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
    for (auto& v : q) {
        unpack_argb(baseCol, v.base);
        unpack_argb(offsCol, v.offs);
    }
    if (g_widescreen) widen_backdrop_sprite(ps, q);
    std::vector<GVert> s = {q[0], q[1], q[3], q[2]};
    PolyState st = ps;
    st.isp |= 1u << 23;
    emit_strip(st, s);
}

// PVR auto-sort: translucent triangles are composited back to front by depth.
void sort_translucent() {
    struct Tri {
        float key;
        uint32_t v;
        uint32_t batch;
    };
    std::vector<Tri> tris;
    std::vector<Batch> keep;
    for (uint32_t bi = 0; bi < g_batches.size(); ++bi) {
        const Batch& b = g_batches[bi];
        if (b.list != 2) {
            keep.push_back(b);
            continue;
        }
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
        if (g_batches.empty() || g_batches.back().list != 2 || g_batches.back().isp != ob.isp ||
            g_batches.back().tsp != ob.tsp || g_batches.back().tcw != ob.tcw)
            g_batches.push_back({ob.isp, ob.tsp, ob.tcw, 2, (uint32_t)g_verts.size(), 0});
        GVert tri[3] = {g_verts[t.v], g_verts[t.v + 1], g_verts[t.v + 2]};
        g_verts.insert(g_verts.end(), tri, tri + 3);
        g_batches.back().count += 3;
    }
}

void parse_ta(const std::vector<uint8_t>& d) {
    g_verts.clear();
    g_batches.clear();
    g_modTris.clear();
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
            case 0:
                emit_strip(ps, strip);
                list = -1;
                o += 32;
                break;
            case 1:
            case 2: o += 32; break;
            case 4:
            case 5: {
                emit_strip(ps, strip);
                if (list < 0) list = (pcw >> 24) & 7;
                ps.list = list;
                ps.pcw = pcw;
                ps.isp = u32(p, 1);
                ps.tsp = u32(p, 2);
                ps.tcw = u32(p, 3);
                isSprite = type == 5;
                // Mirror the obj-control bits into the ISP word (the TA does this).
                ps.isp = (ps.isp & 0xFC1FFFFF) | ((pcw & 8) ? 1u << 25 : 0) | ((pcw & 4) ? 1u << 24 : 0) |
                         ((pcw & 2) ? 1u << 23 : 0) | ((pcw & 1) ? 1u << 22 : 0);
                if (isSprite) {
                    spriteBase = u32(p, 4);
                    spriteOffs = u32(p, 5);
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
                        if (offset) {
                            big = true;
                            for (int k = 0; k < 4; ++k) {
                                ps.face[k] = f32(p + 32, k);
                                ps.faceOffs[k] = f32(p + 32, 4 + k);
                            }
                        } else
                            for (int k = 0; k < 4; ++k) ps.face[k] = f32(p, 4 + k);
                    } else if (vol && col == 2) {
                        big = true;
                        for (int k = 0; k < 4; ++k) ps.face[k] = f32(p + 32, k);
                    }
                }
                o += big ? 64 : 32;
                break;
            }
            case 7: {
                const bool mod = list == 1 || list == 3;
                const bool v64 =
                    mod || isSprite || ps.vtype == 5 || ps.vtype == 6 || (ps.vtype >= 11 && ps.vtype <= 14);
                if (o + (v64 ? 64 : 32) > d.size()) {
                    o = d.size();
                    break;
                }
                if (mod) {                                           // modifier volume triangle
                    if (list == 1) {
                        GVert t[3] = {};
                        t[0].x = f32(p, 1);
                        t[0].y = f32(p, 2);
                        t[0].z = f32(p, 3);
                        t[1].x = f32(p, 4);
                        t[1].y = f32(p, 5);
                        t[1].z = f32(p, 6);
                        t[2].x = f32(p, 7);
                        t[2].y = f32(p + 32, 0);
                        t[2].z = f32(p + 32, 1);
                        g_modTris.insert(g_modTris.end(), t, t + 3);
                    }
                    o += 64;
                    break;
                }
                if (isSprite) {
                    emit_sprite(ps, p, spriteBase, spriteOffs);
                    o += 64;
                    break;
                }
                GVert v;
                decode_vertex(ps, p, v);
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

}  // namespace vs2
