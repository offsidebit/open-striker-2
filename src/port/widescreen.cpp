// Hor+ widescreen for the game's own 3D pipeline.
//
// The engine's graphics library has two calls that define what is on screen:
//   gfx_set_viewport(x0, y0, w, h)          @0C02AFE0  (fr4..fr7; 0,0,640,480)
//   gfx_set_perspective(aspect, near, far, angle) @0C02A830 (fr4..fr6, r4;
//                                           angle in 1/65536 turns)
// The perspective call also derives the frustum planes and the screen-space
// cull bounds that every model drawer tests against; the viewport is the
// window those bounds and the screen transform refer to.
//
// For a display that is `g_wideVisW` units wide (853.3 for 16:9) we
//   * widen the viewport symmetrically around the 4:3 centre,
//   * widen the horizontal half-angle so tan() grows by visW/640, and
//   * raise the aspect by the same factor so the vertical scale is unchanged.
// The mapping of the original 4:3 area is then bit-for-bit the same as before;
// the game simply also projects, keeps (does not cull) and draws everything
// in the extra width. 2D overlays drawn without the projection stay 4:3.
#include <cmath>
#include "rc_runtime.h"
#include "rc_funcs.h"

namespace vs2 {

void gfx_set_viewport_rewritten(Sh4Ctx* c);
void gfx_set_perspective_rewritten(Sh4Ctx* c);
void gfx_draw_sprite_rewritten(Sh4Ctx* c);
void gfx_emit_line_rewritten(Sh4Ctx* c);

void gfx_set_viewport(Sh4Ctx* c) {
    if (g_widescreen && c->fr.f[4] == 0.0f && c->fr.f[6] == 640.0f) {
        const float extra = (g_wideVisW - 640.0f) * 0.5f;
        c->fr.f[4] = -extra;
        c->fr.f[6] = g_wideVisW;
    }
    gfx_set_viewport_rewritten(c);
}

// Convention A (x = cot(a/2), y = aspect * cot(a/2)): widen the angle so
// tan(a/2) grows by k, and raise the aspect by k so y is unchanged.
static void widen_a(Sh4Ctx* c) {
    if (!g_widescreen) return;
    const double k = g_wideVisW / 640.0, turn = 2.0 * 3.14159265358979323846 / 65536.0;
    const double half = (double)(int32_t)c->r[4] * 0.5 * turn;
    c->r[4] = (uint32_t)(int32_t)std::lround(std::atan(std::tan(half) * k) * 2.0 / turn);
    c->fr.f[4] = (float)(c->fr.f[4] * k);
}
// Convention B (x = cot(a/2) / aspect, y = cot(a/2)): the angle sets the
// vertical scale, so only the aspect grows.
static void widen_b(Sh4Ctx* c) {
    if (g_widescreen) c->fr.f[4] = (float)(c->fr.f[4] * (g_wideVisW / 640.0));
}

void gfx_set_perspective(Sh4Ctx* c) {
    widen_a(c);
    gfx_set_perspective_rewritten(c);
}
void gfx_set_perspective_no_frustum(Sh4Ctx* c) {
    widen_a(c);
    gfx_set_perspective_no_frustum_orig(c);
}
void gfx_set_perspective_vertical(Sh4Ctx* c) {
    widen_b(c);
    gfx_set_perspective_vertical_orig(c);
}
void gfx_set_perspective_vertical_no_frustum(Sh4Ctx* c) {
    widen_b(c);
    gfx_set_perspective_vertical_no_frustum_orig(c);
}

// 2D sprites (menu backdrops, panels) size themselves from the viewport width
// (corner = x * scale * width); give them the original 640.
void gfx_draw_sprite(Sh4Ctx* c) {
    if (!g_widescreen) {
        gfx_draw_sprite_rewritten(c);
        return;
    }
    const uint32_t w = R32(0x8C18A8B4);
    const float f640 = 640.0f;
    uint32_t u;
    std::memcpy(&u, &f640, 4);
    W32(0x8C18A8B4, u);
    gfx_draw_sprite_rewritten(c);
    W32(0x8C18A8B4, w);
}

// Pitch markings are also drawn as translucent software-projected lines
// (gfx_begin_lines @0C02D6C0 + gfx_emit_line @0C02DE10). gfx_begin_lines puts
// the screen centre at width/2 and ignores the viewport origin x0 (0 on the
// Dreamcast). Its clip bounds (+-width/2 around the centre) are right; only the
// final position is off by x0, so shift both endpoints here.
void gfx_emit_line(Sh4Ctx* c) {
    if (g_widescreen) {
        const uint32_t x0u = R32(0x8C18A8BC);
        float x0;
        std::memcpy(&x0, &x0u, 4);
        for (uint32_t p : {c->r[5], c->r[6]}) {
            const uint32_t u = R32(p);
            float x;
            std::memcpy(&x, &u, 4);
            x += x0;
            uint32_t v;
            std::memcpy(&v, &x, 4);
            W32(p, v);
        }
    }
    gfx_emit_line_rewritten(c);
}

}  // namespace vs2
