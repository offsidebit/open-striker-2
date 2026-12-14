#include "frame_builder.h"

#include <algorithm>
#include <cmath>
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
bool is_overlay_triangle(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (a.z < 256.0f || b.z < 256.0f || c.z < 256.0f) return false;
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

void FrameBuilder::begin_polygon(const Polygon& polygon) {
    emit_strip(strip_);
    polygon_ = polygon;
}

void FrameBuilder::finish_strip() { emit_strip(strip_); }

void FrameBuilder::shadow_triangle(const Vertex triangle[3]) {
    frame_.shadowVolumes.insert(frame_.shadowVolumes.end(), triangle, triangle + 3);
}

void FrameBuilder::sprite(Vertex corners[4]) {
    if (g_widescreen) widen_backdrop(polygon_.material, corners);
    // A quad as a four-vertex strip A, B, D, C, always Gouraud shaded.
    const Polygon outer = polygon_;
    polygon_.gouraud = true;
    static std::vector<Vertex> quad;   // storage reused between sprites (frames are built on one thread)
    quad.assign({corners[0], corners[1], corners[3], corners[2]});
    emit_strip(quad);
    polygon_ = outer;
}

void FrameBuilder::emit_strip(std::vector<Vertex>& strip) {
    if (strip.size() < 3 || !polygon_.drawn) {
        strip.clear();
        return;
    }
    std::vector<Draw>& draws = frame_.draws;
    if (draws.empty() || draws.back().pass != polygon_.pass || draws.back().material != polygon_.material ||
        draws.back().gpu >= 0)
        draws.push_back({polygon_.material, polygon_.pass, static_cast<uint32_t>(frame_.vertices.size()), 0});
    Draw& draw = draws.back();
    // The offset colour only matters when it is added after texturing or carries the per-vertex fog factor. Where
    // it is unused the game leaves whatever the store queue held (a sprite's header takes its sixth word from it), so
    // it is zeroed: the frame then does not depend on the queue's history.
    const bool offsetUsed = polygon_.material.offsetColour || polygon_.material.fog == Fog::PerVertex;
    for (size_t i = 2; i < strip.size(); ++i) {
        Vertex t[3] = {strip[i - 2], strip[i - 1], strip[i]};
        if (culled(polygon_.cull, t[0], t[1], t[2], (i & 1) != 0)) continue;
        if (!polygon_.gouraud) {   // flat: the colours of the last vertex
            for (int k = 0; k < 2; ++k) {
                std::memcpy(t[k].base, t[2].base, 4);
                std::memcpy(t[k].offset, t[2].offset, 4);
            }
        }
        if (!offsetUsed) {
            std::memset(t[0].offset, 0, 4);
            std::memset(t[1].offset, 0, 4);
            std::memset(t[2].offset, 0, 4);
        }
        // --widescreen: 2D layers arrive in 4:3 screen coordinates and are centred (pillarboxed); full-screen 2D
        // layers (fades, pause dimming) are stretched to cover the whole frame.
        float fullScreen = 0.0f;
        if (g_widescreen && is_overlay_triangle(t[0], t[1], t[2])) {
            const float minX = std::min(t[0].x, std::min(t[1].x, t[2].x)),
                        maxX = std::max(t[0].x, std::max(t[1].x, t[2].x));
            const float minY = std::min(t[0].y, std::min(t[1].y, t[2].y)),
                        maxY = std::max(t[0].y, std::max(t[1].y, t[2].y));
            if (covers_view(minX, maxX, minY, maxY)) fullScreen = 1.0f;
        }
        t[0].fullScreen2d = t[1].fullScreen2d = t[2].fullScreen2d = fullScreen;
        frame_.vertices.insert(frame_.vertices.end(), t, t + 3);
        draw.count += 3;
    }
    strip.clear();
}

}  // namespace vs2::render
