#include "frame_builder.h"

#include <xmmintrin.h>
#include <emmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace vs2 {
extern bool g_widescreen;   // --widescreen (src/hw/boot.cpp)
extern float g_wideVisW;    // visible width in game units under --widescreen
}  // namespace vs2

namespace vs2::render {
namespace {

// The game's 2D overlay layer (HUD, menus, banners) is drawn screen-parallel at a fixed depth (1/w ~ 500). A
// triangle belongs to it only if all three vertices share that depth; 3D geometry near the camera can reach large
// 1/w too, but never with equal depth on all corners of a ground or wall triangle.
constexpr float kOverlayDepth = 256.0f;   // no overlay vertex has a smaller 1/w
bool is_overlay_triangle(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (a.z < kOverlayDepth || b.z < kOverlayDepth || c.z < kOverlayDepth) return false;
    if (std::fabs(a.z - 500.0f) < 0.5f) return false;   // vertices the game clipped at its near plane
    const float tolerance = a.z * 1e-4f;
    return std::fabs(a.z - b.z) <= tolerance && std::fabs(a.z - c.z) <= tolerance;
}

// Whether the bounds cover the whole 640 x 480 view.
bool covers_view(float minX, float maxX, float minY, float maxY) {
    return minX <= 0.5f && maxX >= 639.5f && minY <= 0.5f && maxY >= 479.5f;
}

bool culled(Cull cull, const Vertex& a, const Vertex& b, const Vertex& c, bool flip) {
    if (cull == Cull::None) return false;
    float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (flip) area = -area;
    return cull == Cull::NegativeArea ? area < 0 : area > 0;
}

// --widescreen: screen-space backdrops (the stadium sky) are sprites sized to overfill the 4:3 view and scrolled
// with the camera. Extend such a sprite to the edges of the wide view, carrying the texture mapping along, so the
// extra width shows more of the (repeating) panorama instead of the clear colour.
void widen_backdrop(const Material& material, Vertex q[4]) {
    if (material.wrapU == Wrap::Clamp) return;   // nothing more of the texture to show
    float minX = q[0].x, maxX = q[0].x, minY = q[0].y, maxY = q[0].y;
    for (int i = 1; i < 4; ++i) {
        minX = std::min(minX, q[i].x);
        maxX = std::max(maxX, q[i].x);
        minY = std::min(minY, q[i].y);
        maxY = std::max(maxY, q[i].y);
    }
    if (!covers_view(minX, maxX, minY, maxY)) return;   // not a full-view backdrop
    const float left = -(g_wideVisW - 640.0f) * 0.5f, right = left + g_wideVisW;
    if (minX <= left && maxX >= right) return;          // already covers the wide view
    // affine (x, y) -> (u, v) through A, B, C
    const float e1x = q[1].x - q[0].x, e1y = q[1].y - q[0].y, e2x = q[2].x - q[0].x, e2y = q[2].y - q[0].y;
    const float det = e1x * e2y - e2x * e1y;
    if (std::fabs(det) < 1e-6f) return;
    auto remap = [&](Vertex& v, float x) {
        const float dx = x - q[0].x, dy = v.y - q[0].y;
        const float a = (dx * e2y - e2x * dy) / det, b = (e1x * dy - dx * e1y) / det;
        v.u = q[0].u + a * (q[1].u - q[0].u) + b * (q[2].u - q[0].u);
        v.v = q[0].v + a * (q[1].v - q[0].v) + b * (q[2].v - q[0].v);
        v.x = x;
    };
    Vertex r[4] = {q[0], q[1], q[2], q[3]};
    for (int i = 0; i < 4; ++i) {
        if (q[i].x == minX && minX > left)
            remap(r[i], left);
        else if (q[i].x == maxX && maxX < right)
            remap(r[i], right);
    }
    for (int i = 0; i < 4; ++i) q[i] = r[i];
}

}  // namespace

void FrameBuilder::shadow_triangle(const Vertex triangle[3]) {
    frame_.shadowVolumes.insert(frame_.shadowVolumes.end(), triangle, triangle + 3);
}

void FrameBuilder::sprite(Vertex corners[4]) {
    if (g_widescreen) widen_backdrop(polygon_.material, corners);
    // A quad as a four-vertex strip A, B, D, C, always Gouraud shaded.
    const bool gouraud = polygon_.gouraud;
    polygon_.gouraud = true;
    finish_strip();
    Vertex* strip = strip_space(4);
    strip[0] = corners[0];
    strip[1] = corners[1];
    strip[2] = corners[3];
    strip[3] = corners[2];
    finish_strip();
    polygon_.gouraud = gouraud;
}

Draw& FrameBuilder::current_draw() {
    std::vector<Draw>& draws = frame_.draws;
    if (!draws.empty() && draw_ == draws.size() - 1) return draws.back();
    if (draws.empty() || draws.back().pass != polygon_.pass || draws.back().material != polygon_.material ||
        draws.back().gpu >= 0)
        draws.push_back({polygon_.material, polygon_.pass, static_cast<uint32_t>(frame_.indices.size()), 0});
    draw_ = static_cast<uint32_t>(draws.size() - 1);
    return draws.back();
}

void FrameBuilder::strip_to_end() {
    FrameVector<Vertex>& vertices = *vertices_;
    const size_t end = vertices.size();
    if (stripFirst_ + stripLength_ == end) return;
    vertices.resize(end + stripLength_);
    std::memcpy(&vertices[end], &vertices[stripFirst_], stripLength_ * sizeof(Vertex));
    stripFirst_ = static_cast<uint32_t>(end);
}

void FrameBuilder::own_vertices() {
    if (!shares_vertices()) return;
    const FrameVector<Vertex>& shared = *vertices_;
    FrameVector<Vertex>& own = frame_.vertices;
    const size_t corners = frame_.indices.size();
    own.resize(corners + stripLength_);
    for (size_t i = 0; i < corners; ++i) {
        own[i] = shared[frame_.indices[i]];
        frame_.indices[i] = static_cast<uint32_t>(i);
    }
    for (uint32_t i = 0; i < stripLength_; ++i) own[corners + i] = shared[stripFirst_ + i];
    stripFirst_ = static_cast<uint32_t>(corners);
    vertices_ = &own;
}

void FrameBuilder::finish_strip() {
    const uint32_t count = stripLength_;
    if (count == 0) return;
    strip_to_end();
    stripLength_ = 0;
    if (count < 3 || !polygon_.drawn) {
        (*vertices_).resize(stripFirst_);
        return;
    }
    // The offset colour only matters when it is added after texturing or carries the per-vertex fog factor. Where
    // it is unused the game leaves whatever the store queue held (a sprite's header takes its sixth word from it), so
    // it is zeroed: the frame then does not depend on the queue's history.
    if (!uses_offset())
        for (uint32_t i = 0; i < count; ++i) std::memset((*vertices_)[stripFirst_ + i].offset, 0, 4);
    if (polygon_.gouraud || share_flat_colours(count))
        emit_shared_strip(count);
    else
        emit_flat_strip(count);
}

// --widescreen: 2D layers arrive in 4:3 screen coordinates and are centred (pillarboxed). The ones meant to reach the
// sides of the screen are stretched to cover the whole frame: full-screen layers (fades, pause dimming) and bands drawn
// with a margin past both sides (the black bars of the replays).
static bool stretched_layer(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (!g_widescreen || !is_overlay_triangle(a, b, c)) return false;
    constexpr float kMargin = 16.0f;
    const float minX = std::min(a.x, std::min(b.x, c.x)), maxX = std::max(a.x, std::max(b.x, c.x));
    if (minX <= -kMargin && maxX >= 640.0f + kMargin) return true;
    return covers_view(minX, maxX, std::min(a.y, std::min(b.y, c.y)), std::max(a.y, std::max(b.y, c.y)));
}

// The strip's vertices stay where they are and its triangles refer to them.
void FrameBuilder::emit_shared_strip(uint32_t count) {
    Draw& draw = current_draw();
    FrameVector<Vertex>& vertices = (*vertices_);
    const size_t before = frame_.indices.size();
    frame_.indices.resize(before + (count - 2) * 3);
    uint32_t* index = frame_.indices.data() + before;
    float nearest = 0.0f;
    const Vertex* const strip = &vertices[stripFirst_];
    if (g_widescreen)
        for (uint32_t i = 0; i < count; ++i) nearest = std::max(nearest, strip[i].z);
    if (nearest < kOverlayDepth) {
        // The usual strip, with no overlay triangle in it. Which triangles face the camera follows no pattern, so each
        // is written and then kept or not, without a branch.
        const float keepSign = polygon_.cull == Cull::None ? 0.0f : polygon_.cull == Cull::NegativeArea ? 1.0f : -1.0f;
        const float signs[2] = {keepSign, -keepSign};   // every other triangle of a strip is wound the other way
        for (uint32_t i = 2; i < count; ++i) {
            index[0] = stripFirst_ + i - 2;
            index[1] = stripFirst_ + i - 1;
            index[2] = stripFirst_ + i;
            const Vertex &a = strip[i - 2], &b = strip[i - 1], &c = strip[i];
            const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            index += area * signs[i & 1] < 0.0f ? 0 : 3;
        }
        count = 0;   // done
    }
    for (uint32_t i = 2; i < count; ++i) {
        const uint32_t at = stripFirst_ + i;
        const Vertex &a = vertices[at - 2], &b = vertices[at - 1], &c = vertices[at];
        if (culled(polygon_.cull, a, b, c, (i & 1) != 0)) continue;
        if (stretched_layer(a, b, c)) {   // marked per triangle: its own vertices
            Vertex own[3] = {a, b, c};
            for (Vertex& v : own) {
                v.fullScreen2d = 1.0f;
                *index++ = static_cast<uint32_t>(vertices.size());
                vertices.push_back(v);
            }
            continue;
        }
        index[0] = at - 2;
        index[1] = at - 1;
        index[2] = at;
        index += 3;
    }
    const size_t added = static_cast<size_t>(index - (frame_.indices.data() + before));
    frame_.indices.resize(before + added);
    draw.count += static_cast<uint32_t>(added);
    if (added == 0) vertices.resize(stripFirst_);
}

// Under flat shading a triangle has the colours of its last vertex. When those are the same all along the strip (nine
// strips in ten), it is drawn like a Gouraud one, sharing its vertices: the first two take the same colours.
bool FrameBuilder::share_flat_colours(uint32_t count) {
    static_assert(offsetof(Vertex, offset) == offsetof(Vertex, base) + 4);
    Vertex* strip = &(*vertices_)[stripFirst_];
    const auto colours = [](Vertex& v) { return reinterpret_cast<uint8_t*>(&v) + offsetof(Vertex, base); };
    for (uint32_t i = 3; i < count; ++i)
        if (std::memcmp(colours(strip[i]), colours(strip[2]), 8) != 0) return false;
    std::memcpy(colours(strip[0]), colours(strip[2]), 8);
    std::memcpy(colours(strip[1]), colours(strip[2]), 8);
    return true;
}

// Flat shading with colours that change along the strip: no vertex is shared.
void FrameBuilder::emit_flat_strip(uint32_t count) {
    static std::vector<Vertex> strip;   // storage reused (frames are built on one thread)
    strip.assign((*vertices_).end() - count, (*vertices_).end());
    (*vertices_).resize(stripFirst_);
    Draw& draw = current_draw();
    for (uint32_t i = 2; i < count; ++i) {
        Vertex t[3] = {strip[i - 2], strip[i - 1], strip[i]};
        if (culled(polygon_.cull, t[0], t[1], t[2], (i & 1) != 0)) continue;
        const float fullScreen = stretched_layer(t[0], t[1], t[2]) ? 1.0f : 0.0f;
        for (Vertex& v : t) {
            std::memcpy(v.base, t[2].base, 4);
            std::memcpy(v.offset, t[2].offset, 4);
            v.fullScreen2d = fullScreen;
            frame_.indices.push_back(static_cast<uint32_t>((*vertices_).size()));
            (*vertices_).push_back(v);
        }
        draw.count += 3;
    }
}

void FrameBuilder::mesh_triangles(uint32_t first, const MeshTriangle* triangles, uint32_t count, float nearest) {
    if (count == 0 || !polygon_.drawn) return;
    Draw& draw = current_draw();
    FrameVector<Vertex>& vertices = (*vertices_);
    const size_t before = frame_.indices.size();
    frame_.indices.resize(before + count * 3);
    uint32_t* index = frame_.indices.data() + before;
    if (polygon_.gouraud && !(g_widescreen && nearest >= kOverlayDepth)) {
        // The usual mesh. Which triangles face the camera follows no pattern, so each is written and then kept or not,
        // without a branch.
        const float keepSign = polygon_.cull == Cull::None ? 0.0f : polygon_.cull == Cull::NegativeArea ? 1.0f : -1.0f;
        const float signs[2] = {keepSign, -keepSign};
        const Vertex* const v = &vertices[first];
        const MeshTriangle* t = triangles;
        // Four at a time.
        const __m128 keepSigns = _mm_set1_ps(keepSign);
        const __m128i firsts = _mm_set1_epi32(static_cast<int>(first)), zeros = _mm_setzero_si128();
        const auto corner_xy = [&](int corner, __m128& x, __m128& y) {
            const auto xy = [&](int i) { return reinterpret_cast<const __m64*>(&v[t[i].corner[corner]].x); };
            const __m128 low = _mm_loadh_pi(_mm_loadl_pi(_mm_setzero_ps(), xy(0)), xy(1));
            const __m128 high = _mm_loadh_pi(_mm_loadl_pi(_mm_setzero_ps(), xy(2)), xy(3));
            x = _mm_shuffle_ps(low, high, _MM_SHUFFLE(2, 0, 2, 0));
            y = _mm_shuffle_ps(low, high, _MM_SHUFFLE(3, 1, 3, 1));
        };
        // The last ones are left to the loop below: each index store here writes one entry too many.
        for (; triangles + count - t > 4; t += 4) {
            __m128 ax, ay, bx, by, cx, cy;
            corner_xy(0, ax, ay);
            corner_xy(1, bx, by);
            corner_xy(2, cx, cy);
            const __m128 area = _mm_sub_ps(_mm_mul_ps(_mm_sub_ps(bx, ax), _mm_sub_ps(cy, ay)),
                                           _mm_mul_ps(_mm_sub_ps(cx, ax), _mm_sub_ps(by, ay)));
            const __m128i two = _mm_loadu_si128(reinterpret_cast<const __m128i*>(t));
            const __m128i more = _mm_loadu_si128(reinterpret_cast<const __m128i*>(t + 2));
            const __m128i corners[4] = {_mm_unpacklo_epi16(two, zeros), _mm_unpackhi_epi16(two, zeros),
                                        _mm_unpacklo_epi16(more, zeros), _mm_unpackhi_epi16(more, zeros)};
            const __m128 odd = _mm_shuffle_ps(
                _mm_castsi128_ps(_mm_unpackhi_epi32(corners[0], corners[1])),
                _mm_castsi128_ps(_mm_unpackhi_epi32(corners[2], corners[3])), _MM_SHUFFLE(3, 2, 3, 2));
            const __m128 signs4 = _mm_xor_ps(keepSigns, _mm_castsi128_ps(_mm_slli_epi32(_mm_castps_si128(odd), 31)));
            const int away = _mm_movemask_ps(_mm_cmplt_ps(_mm_mul_ps(area, signs4), _mm_setzero_ps()));
            for (int i = 0; i < 4; ++i) {
                _mm_storeu_si128(reinterpret_cast<__m128i*>(index), _mm_add_epi32(corners[i], firsts));
                index += away >> i & 1 ? 0 : 3;
            }
        }
        for (; t != triangles + count; ++t) {
            index[0] = first + t->corner[0];
            index[1] = first + t->corner[1];
            index[2] = first + t->corner[2];
            const Vertex &a = v[t->corner[0]], &b = v[t->corner[1]], &c = v[t->corner[2]];
            const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            index += area * signs[t->odd] < 0.0f ? 0 : 3;
        }
    } else {
        for (const MeshTriangle* t = triangles; t != triangles + count; ++t) {
            Vertex own[3] = {vertices[first + t->corner[0]], vertices[first + t->corner[1]], vertices[first + t->corner[2]]};
            if (culled(polygon_.cull, own[0], own[1], own[2], t->odd != 0)) continue;
            // Flat shading gives the triangle the colours of its last vertex, and a stretched layer is marked per
            // triangle: it has its own vertices then, unless they already are like that.
            const bool stretched = stretched_layer(own[0], own[1], own[2]);
            bool shared = !stretched;
            if (!polygon_.gouraud)
                for (int i = 0; i < 2; ++i)
                    if (std::memcmp(own[i].base, own[2].base, 4) != 0 || std::memcmp(own[i].offset, own[2].offset, 4) != 0) {
                        std::memcpy(own[i].base, own[2].base, 4);
                        std::memcpy(own[i].offset, own[2].offset, 4);
                        shared = false;
                    }
            for (int i = 0; i < 3; ++i) {
                if (shared) {
                    *index++ = first + t->corner[i];
                } else {
                    own[i].fullScreen2d = stretched ? 1.0f : 0.0f;
                    *index++ = static_cast<uint32_t>(vertices.size());
                    vertices.push_back(own[i]);
                }
            }
        }
    }
    const size_t added = static_cast<size_t>(index - (frame_.indices.data() + before));
    frame_.indices.resize(before + added);
    draw.count += static_cast<uint32_t>(added);
}

}  // namespace vs2::render
