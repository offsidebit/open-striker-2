// Drawing one software-projected line, and the four-vertex quad that stands for a zero-length line (a point).
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kLineMatrix = 0x0C18A938;          // the matrix pushed for the line pass
constexpr uint32_t kViewMatrixStack = 0x0C1AD32C;     // +8: the matrix the line is post-multiplied with
constexpr uint32_t kCameraMatrixStack = 0x0C1AD320;   // +8: the second one (flag bit 1)
constexpr uint32_t kMatrixOffset = 8;
constexpr uint32_t kHalfWidth = 0x0C1B1700, kHalfHeight = 0x0C1B1704;   // screen centre
constexpr uint32_t kListHeads = 0x0C20F398;           // pointer to the display-list head words
constexpr uint32_t kHeadFlagBits = 0xFC000000, kHeadQueueBits = 0x03FFFFFF;
constexpr uint32_t kUseCameraMatrix = 2, kSecondList = 1;

// x, y of the homogeneous point at `point` to screen coordinates (an fdiv and two fmac).
void project(LinePoint& point) {
    const float inverseW = 1.0f / point.z;
    point.x = inverseW * point.x + load<float>(kHalfWidth);
    point.y = inverseW * point.y + load<float>(kHalfHeight);
}

// gfx_draw_line_ex (0C02D430): draws the line from `start` to `end` into display list `flags & 1` (flag bit 1:
// also post-multiply the camera matrix) and stores the emitted queue position in the list's head word. Returns 1,
// or 0 when the line is clipped away (the head word is then left alone).
uint32_t draw_line_ex(uint32_t start, uint32_t end, uint32_t colour, uint32_t flags) {
    uint32_t queue = call::gfx_begin_lines(flags);
    call::gfx_mtx_push(kLineMatrix);
    call::gfx_mtx_post_multiply(load<uint32_t>(kViewMatrixStack + kMatrixOffset));
    if (flags & kUseCameraMatrix) call::gfx_mtx_post_multiply(load<uint32_t>(kCameraMatrixStack + kMatrixOffset));
    call::gfx_draw_lines_default();
    LinePoint from, to;
    call::gfx_mtx_transform_point(start, from);
    call::gfx_mtx_transform_point(end, to);
    call::gfx_mtx_pop(1u);
    if (call::gfx_clip_line_near(from, to) == 0) return 0;
    if (call::gfx_clip_line(from, to) == 0) return 0;
    project(from);
    project(to);
    queue = call::gfx_emit_line(queue, from, to, colour);
    const uint32_t heads = load<uint32_t>(kListHeads);
    const uint32_t head = (flags & kSecondList) ? heads + 8 : heads;
    store<uint32_t>(head, (load<uint32_t>(head) & kHeadFlagBits) | (queue & kHeadQueueBits));
    return 1;
}

}  // namespace

// gfx_draw_line: gfx_draw_line_ex with flags 0 (the original branches into it).
uint32_t gfx_draw_line(uint32_t start, uint32_t end, uint32_t colour) { return draw_line_ex(start, end, colour, 0); }

// gfx_emit_wide_line_four_vertices: the four corners of the square of half side `half` around `point` (z kept),
// in strip order (-,-), (+,-), (-,+), (+,+), written as a TA strip by ta_write_strip_vertex(destination, corners,
// value).
void gfx_emit_wide_line_four_vertices(uint32_t destination, LinePoint& point, uint32_t value, float half) {
    const auto corner = [&](bool plusX, bool plusY) -> math::Vec3 {
        return {plusX ? point.x + half : point.x - half, plusY ? point.y + half : point.y - half, point.z};
    };
    LineQuad corners = {{corner(false, false), corner(true, false), corner(false, true), corner(true, true)}};
    call::ta_write_strip_vertex(destination, corners, value);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D360, gfx_draw_line, game::gfx::gfx_draw_line)
VS2_GAME_FUNCTION(0x0C02DD90, gfx_emit_wide_line_four_vertices, game::gfx::gfx_emit_wide_line_four_vertices)
