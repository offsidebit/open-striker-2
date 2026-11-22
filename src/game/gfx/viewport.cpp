// Viewport, clipping and projection setup of the graphics library, and the line clipper's helpers.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "rc_runtime.h"

namespace vs2::game::gfx {
namespace {

// --- Viewport block (floats) -----------------------------------------------------

constexpr uint32_t kViewportWidth = 0x0C18A8B4;
constexpr uint32_t kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kViewportOffsetX = 0x0C18A8BC;
constexpr uint32_t kViewportOffsetY = 0x0C18A8C0;
// The float stored by gfx_set_active_ctx; copied to kLutScale when the lookup table is built.
constexpr uint32_t kActiveContextValue = 0x0C18A8C8;
constexpr uint32_t kLutScale = 0x0C1BED24;
constexpr uint32_t kLutAux = 0x0C1BEFC0;  // cleared before the table is built

// Three 3- or 4-float rectangles written by gfx_set_viewport_rect.
constexpr uint32_t kRectA = 0x0C18A8D0;  // x, y, z, z + 1
constexpr uint32_t kRectB = 0x0C18A8E0;  // x, y, z + 1
constexpr uint32_t kRectC = 0x0C18A8F0;  // 0, 0, 1

// Clip planes: `second` at +0, `-first` at +4.
constexpr uint32_t kClipPlanes = 0x0C18A920;
// Clip routines are selected by patching two pairs of words in their literal pools.
constexpr uint32_t kClipPatchA = 0x0C02BC88;
constexpr uint32_t kClipPatchB = 0x0C02BCF8;
constexpr uint32_t kClipDefaultA = 0x0C037720, kClipDefaultB = 0x0C037722;
constexpr uint32_t kClipCustomA = 0x0C038840, kClipCustomB = 0x0C038842;

// Mode words.
constexpr uint32_t kModeWordA = 0x0C1B16D0;  // 1 or 2, shifted into bits 29..30
constexpr uint32_t kModeWordB = 0x0C1B16D4;  // 1 or -1
constexpr uint32_t kModeAShift = 29;
constexpr uint32_t kModeAAlternate = 2;
constexpr int32_t kModeBAlternate = -1;

// Scale block: reciprocals at +0/+4, the scales themselves at +8/+12.
constexpr uint32_t kScaleBlock = 0x0C1B16F0;

// Outcode bounds: four floats, multiplied by the point's depth.
constexpr uint32_t kOutcodeBounds = 0x0C1B1700;

// Texture index bitmap used by gfx_tex_free_index.
constexpr uint32_t kTextureBitmapPointer = 0x0C1B16E8;

constexpr uint32_t kLineStateA = 0x0C18A930, kLineStateB = 0x0C18A934;
constexpr uint32_t kContextFloat = 0x0C20E1A8;
constexpr uint32_t kNearPlane = 0x0C20E19C;  // z of the near plane used by the line clipper

// Lookup table: 32 rows of 128 floats, built from the cosine-like curve below.
constexpr uint32_t kLookupTable = 0x0C1AD690;
constexpr int32_t kLutRows = 32, kLutColumns = 128;
constexpr float kLutStep = 0.29289305f;  // 1 - 1/sqrt(2), the span of the curve
constexpr float kLutBase = 0x1.6A09ECp-1f;  // 1/sqrt(2) as the game stores it (0x3F3504F6)
constexpr float kLutLastColumn = 127.0f;

}  // namespace

// Writes the 4x4 matrix that maps normalised device coordinates to the screen: half-extent scale (the y axis
// flipped, z halved) plus a translation by half the viewport and its offset.
void gfx_screen_matrix(uint32_t out) {
    constexpr float kHalf = 0.5f;
    const Matrix4 matrix(out);
    matrix.set_element(ScreenMatrix::kScaleX, load<float>(kViewportWidth) * kHalf);
    for (uint32_t index : {1u, 2u, 3u, 4u}) matrix.set_element(index, 0.0f);
    matrix.set_element(ScreenMatrix::kScaleY, -(load<float>(kViewportHeight) * kHalf));
    for (uint32_t index : {6u, 7u, 8u, 9u}) matrix.set_element(index, 0.0f);
    matrix.set_element(ScreenMatrix::kScaleZ, -0.5f);
    matrix.set_element(11, 0.0f);
    float x = kHalf * load<float>(kViewportWidth) + load<float>(kViewportOffsetX);
    matrix.set_element(ScreenMatrix::kTranslateX, x);
    float y = kHalf * load<float>(kViewportHeight) + load<float>(kViewportOffsetY);
    matrix.set_element(ScreenMatrix::kTranslateY, y);
    matrix.set_element(ScreenMatrix::kTranslateZ, kHalf);
    matrix.set_element(ScreenMatrix::kCornerW, 1.0f);
}

void gfx_set_ctx_1(float value) { store<float>(kContextFloat, value); }

// Builds the 32 x 128 lookup table: for row r and column c, with q = (2 x^2 - 1)^2 and
// x = c * step / 127 + 1/sqrt(2), the entry is q for rows 0 and 1 and q^r for the others.
void gfx_build_lut() {
    store<float>(kLutScale, load<float>(kActiveContextValue));
    store<uint32_t>(kLutAux, 0);
    for (int32_t row = 0; row < kLutRows; ++row) {
        const uint32_t rowAddress = kLookupTable + static_cast<uint32_t>(row) * 512;
        for (int32_t column = 0; column < kLutColumns; ++column) {
            const uint32_t entry = rowAddress + 4 * column;
            float power = 1.0f;
            store<float>(entry, 0.0f);
            float x = static_cast<float>(column) * kLutStep;
            x /= kLutLastColumn;
            x += kLutBase;
            x *= x;
            x += x;
            x -= 1.0f;
            x *= x;
            if (row >= 2) {
                for (int32_t i = 0; i < row; ++i) power *= x;
                store<float>(entry, power);
            } else {
                store<float>(entry, x);
            }
        }
    }
}

// Stores the value both as the active context scale and as the copy used by the lookup table.
void gfx_set_active_ctx(float value) {
    store<float>(kActiveContextValue, value);
    store<float>(kLutScale, value);
}

// Stores a viewport size (x, y, z read from `source`) in three overlapping layouts.
void gfx_set_viewport_rect(uint32_t source) {
    const Float3 size(source);
    const float z = size.z();
    const float x = size.x();
    const float y = size.y();
    const float zPlusOne = z + 1.0f;
    const Float4 rect_a(kRectA);
    rect_a.set_x(x);
    rect_a.set_y(y);
    rect_a.set_z(z);
    rect_a.set_w(zPlusOne);
    const Float3 rect_b(kRectB);
    rect_b.set_x(x);
    rect_b.set_y(y);
    rect_b.set_z(zPlusOne);
    const Float3 rect_c(kRectC);
    rect_c.set_x(0.0f);
    rect_c.set_y(0.0f);
    rect_c.set_z(1.0f);
}

// Stores the clip planes and selects the clip routines: the custom ones when `second` > 0 and `first` is not
// negative, the default ones otherwise.
void gfx_set_clip_planes(float first, float second) {
    const ClipPlanes planes(kClipPlanes);
    planes.set_second(second);
    planes.set_negated_first(-first);
    const bool custom = second > 0.0f && !(0.0f > first);
    const uint32_t a = custom ? kClipCustomA : kClipDefaultA;
    const uint32_t b = custom ? kClipCustomB : kClipDefaultB;
    const PatchedPair patch_a(kClipPatchA), patch_b(kClipPatchB);
    patch_a.set_first(a);
    patch_a.set_second(a);
    patch_b.set_first(b);
    patch_b.set_second(b);
}

void gfx_set_draw_source_mode_bits(uint32_t mode) {
    if (mode != kModeAAlternate) mode = 1;
    store<uint32_t>(kModeWordA, op_shad(mode, kModeAShift));
}

void gfx_set_draw_emit_sign(int32_t mode) {
    if (mode != kModeBAlternate) mode = 1;
    store<int32_t>(kModeWordB, mode);
}

// Stores two scale factors and their reciprocals.
void gfx_set_scale_inv(float first, float second) {
    const ScaleBlock scales(kScaleBlock);
    scales.set_inverse_first(1.0f / first);
    scales.set_inverse_second(1.0f / second);
    scales.set_first(first);
    scales.set_second(second);
}

// Clears a texture index's bit in the bitmap at kTextureBitmapPointer.
void gfx_tex_free_index(int32_t index) {
    const uint32_t mask = 1u << (index & 31);
    const uint32_t wordAddress = load<uint32_t>(kTextureBitmapPointer) + 4 * static_cast<uint32_t>(index >> 5);
    store<uint32_t>(wordAddress, load<uint32_t>(wordAddress) & ~mask);
}

void gfx_set_line_segment_length(float value) { store<float>(kLineStateA, value); }
void gfx_set_line_width(float value) { store<float>(kLineStateB, value); }

// Intersects the segment `from`-`to` (points of x, y, depth) with the near plane and writes the clipped point.
void gfx_clip_intersect_near(uint32_t from, uint32_t to, uint32_t out) {
    const Float3 start(from), end(to), clipped(out);
    const float near = load<float>(kNearPlane);
    const float fromDepth = start.z();
    const float toDepth = end.z();
    const float t = (near - fromDepth) / (toDepth - fromDepth);
    clipped.set_z(near);
    const float x0 = start.x();
    clipped.set_x(t * (end.x() - x0) + x0);
    const float y0 = start.y();
    clipped.set_y(t * (end.y() - y0) + y0);
}

// Cohen-Sutherland outcode of a projected point (x, y, depth) against the screen bounds scaled by its depth:
// 2 right, 1 left, 8 above, 4 below.
int32_t gfx_line_outcode(uint32_t point) {
    const Float3 projected(point);
    const OutcodeBounds bounds(kOutcodeBounds);
    const float x = projected.x();
    const float y = projected.y();
    const float depth = projected.z();
    const float right = depth * bounds.right();
    const float top = depth * bounds.top();
    const float left = depth * bounds.left();
    const float bottom = depth * bounds.bottom();
    int32_t code = 0;
    if (x > right) {
        code = 2;
    } else if (left > x) {
        code = 1;
    }
    if (y > top) {
        code |= 8;
    } else if (bottom > y) {
        code |= 4;
    }
    return code;
}

// The line clipper's side planes pass through the eye: x = k * depth (left/right) and y = k * depth (top/bottom),
// k being one of the outcode bounds. These two write the point where the segment start-end meets such a plane.
// A segment of constant depth meets it at that depth; when the clipped coordinate is constant as well, the other
// coordinate already in `out` (the endpoint being replaced) is kept.
void gfx_clip_point_to_x_slope(uint32_t from, uint32_t to, uint32_t out, float slope) {
    const Float3 start(from), end(to), clipped(out);
    const float x0 = start.x(), y0 = start.y(), z0 = start.z();
    const float dy = end.y() - y0;
    const float dz = end.z() - z0;
    const float dx = end.x() - x0;
    float x, y, z;
    if (dz == 0.0f) {
        z = z0;
        x = slope * z0;
        y = dx == 0.0f ? clipped.y() : dy * (x - x0) / dx + y0;
    } else {
        z = (dz * x0 - dx * z0) / (slope * dz - dx);
        x = slope * z;
        y = dy * (z - z0) / dz + y0;
    }
    clipped.set_x(x);
    clipped.set_y(y);
    clipped.set_z(z);
}

void gfx_clip_point_to_y_slope(uint32_t from, uint32_t to, uint32_t out, float slope) {
    const Float3 start(from), end(to), clipped(out);
    const float x0 = start.x(), y0 = start.y(), z0 = start.z();
    const float dy = end.y() - y0;
    const float dz = end.z() - z0;
    const float dx = end.x() - x0;
    float x, y, z;
    if (dz == 0.0f) {
        z = z0;
        y = slope * z0;
        x = dy == 0.0f ? clipped.x() : dx * (y - y0) / dy + x0;
    } else {
        z = (dz * y0 - dy * z0) / (slope * dz - dy);
        y = slope * z;
        x = dx * (z - z0) / dz + x0;
    }
    clipped.set_x(x);
    clipped.set_y(y);
    clipped.set_z(z);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02AF00, gfx_screen_matrix, game::gfx::gfx_screen_matrix)
VS2_GAME_FUNCTION(0x0C02B420, gfx_set_ctx_1, game::gfx::gfx_set_ctx_1)
VS2_GAME_FUNCTION(0x0C02B500, gfx_build_lut, game::gfx::gfx_build_lut)
VS2_GAME_FUNCTION(0x0C02B690, gfx_set_active_ctx, game::gfx::gfx_set_active_ctx)
VS2_GAME_FUNCTION(0x0C02B6F0, gfx_set_viewport_rect, game::gfx::gfx_set_viewport_rect)
VS2_GAME_FUNCTION(0x0C02B800, gfx_set_clip_planes, game::gfx::gfx_set_clip_planes)
VS2_GAME_FUNCTION(0x0C02BD80, gfx_set_draw_source_mode_bits, game::gfx::gfx_set_draw_source_mode_bits)
VS2_GAME_FUNCTION(0x0C02BDB0, gfx_set_draw_emit_sign, game::gfx::gfx_set_draw_emit_sign)
VS2_GAME_FUNCTION(0x0C02C7F6, gfx_set_scale_inv, game::gfx::gfx_set_scale_inv)
VS2_GAME_FUNCTION(0x0C02D32C, gfx_tex_free_index, game::gfx::gfx_tex_free_index)
VS2_GAME_FUNCTION(0x0C02D3E0, gfx_set_line_segment_length, game::gfx::gfx_set_line_segment_length)
VS2_GAME_FUNCTION(0x0C02D3F0, gfx_set_line_width, game::gfx::gfx_set_line_width)
VS2_GAME_FUNCTION(0x0C02D770, gfx_clip_intersect_near, game::gfx::gfx_clip_intersect_near)
VS2_GAME_FUNCTION(0x0C02D7B0, gfx_line_outcode, game::gfx::gfx_line_outcode)
VS2_GAME_FUNCTION(0x0C02D870, gfx_clip_point_to_x_slope, game::gfx::gfx_clip_point_to_x_slope)
VS2_GAME_FUNCTION(0x0C02D900, gfx_clip_point_to_y_slope, game::gfx::gfx_clip_point_to_y_slope)
