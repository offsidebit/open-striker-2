// Drawing one software-projected line, and the four-vertex quad that stands for a zero-length line (a point).
#include <cstdint>

#include "abi.h"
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

constexpr uint32_t kBeginLines = 0x0C02D6C0;          // gfx_begin_lines(flags) -> queue
constexpr uint32_t kMatrixPush = 0x0C0297D0;          // gfx_mtx_push(matrix)
constexpr uint32_t kMatrixPostMultiply = 0x0C029420;  // gfx_mtx_post_multiply(matrix)
constexpr uint32_t kDrawLinesDefault = 0x0C0294E0;    // gfx_draw_lines_default()
constexpr uint32_t kTransformPoint = 0x0C0286F0;      // gfx_mtx_transform_point(point, out)
constexpr uint32_t kMatrixPop = 0x0C029780;           // gfx_mtx_pop(levels)
constexpr uint32_t kClipLineNear = 0x0C02DA80;        // gfx_clip_line_near(start, end) -> visible
constexpr uint32_t kClipLine = 0x0C02D990;            // gfx_clip_line(start, end) -> visible
constexpr uint32_t kEmitLine = 0x0C02DE10;            // gfx_emit_line(queue, start, end, colour) -> queue
constexpr uint32_t kWriteStrip = 0x0C02DAF0;          // ta_write_strip_vertex(destination, corners, value)

// The frame of gfx_draw_line_ex: r14 and pr (8 bytes) over 48 bytes of locals - start and end arguments at +0 and
// +4, the queue at +8, the transformed end at +12 and start at +28 (x, y, z, w), the colour at +44.
constexpr uint32_t kFrameBytes = 56;
constexpr uint32_t kStartArgument = 0, kEndArgument = 4, kQueue = 8, kEnd = 12, kStart = 28, kColour = 44;
constexpr uint32_t kX = 0, kY = 4, kW = 8;

// x, y of the homogeneous point at `point` to screen coordinates (an fdiv and two fmac).
void project(uint32_t point) {
    const float inverseW = 1.0f / load<float>(point + kW);
    store<float>(point + kX, inverseW * load<float>(point + kX) + load<float>(kHalfWidth));
    store<float>(point + kY, inverseW * load<float>(point + kY) + load<float>(kHalfHeight));
}

// gfx_draw_line_ex (0C02D430): draws the line from `start` to `end` into display list `flags & 1` (flag bit 1:
// also post-multiply the camera matrix) and stores the emitted queue position in the list's head word. Returns 1,
// or 0 when the line is clipped away (the head word is then left alone).
uint32_t draw_line_ex(uint32_t start, uint32_t end, uint32_t colour, uint32_t flags) {
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[52], g_cpu.r[14]);
    store<uint32_t>(frame[48], g_cpu.pr);
    store<uint32_t>(frame[kColour], colour);
    store<uint32_t>(frame[kStartArgument], start);
    store<uint32_t>(frame[kEndArgument], end);
    store<uint32_t>(frame[kQueue], call_game<uint32_t>(kBeginLines, flags));
    call_game(kMatrixPush, kLineMatrix);
    call_game(kMatrixPostMultiply, load<uint32_t>(kViewMatrixStack + kMatrixOffset));
    if (flags & kUseCameraMatrix) call_game(kMatrixPostMultiply, load<uint32_t>(kCameraMatrixStack + kMatrixOffset));
    call_game(kDrawLinesDefault);
    call_game(kTransformPoint, load<uint32_t>(frame[kStartArgument]), frame[kStart]);
    call_game(kTransformPoint, load<uint32_t>(frame[kEndArgument]), frame[kEnd]);
    call_game(kMatrixPop, 1u);
    if (call_game<int32_t>(kClipLineNear, frame[kStart], frame[kEnd]) == 0) return 0;
    if (call_game<int32_t>(kClipLine, frame[kStart], frame[kEnd]) == 0) return 0;
    project(frame[kStart]);
    project(frame[kEnd]);
    const uint32_t queue =
        call_game<uint32_t>(kEmitLine, load<uint32_t>(frame[kQueue]), frame[kStart], frame[kEnd], frame[kColour]);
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
// value). The corners are in the original's frame (r14, pr, 52 bytes: `value` at +0, the corners at +4).
uint32_t gfx_emit_wide_line_four_vertices(uint32_t destination, uint32_t point, uint32_t value, float half) {
    const GuestFrame frame(60);
    store<uint32_t>(frame[56], g_cpu.r[14]);
    store<uint32_t>(frame[52], g_cpu.pr);
    store<uint32_t>(frame[0], value);
    const uint32_t corners = frame[4];
    const auto corner = [&](uint32_t index, bool plusX, bool plusY) {
        const uint32_t c = corners + 12 * index;
        store<float>(c, plusX ? load<float>(point) + half : load<float>(point) - half);
        store<float>(c + 4, plusY ? load<float>(point + 4) + half : load<float>(point + 4) - half);
        store<float>(c + 8, load<float>(point + 8));
    };
    corner(0, false, false);
    corner(1, true, false);
    corner(2, false, true);
    corner(3, true, true);
    return call_game<uint32_t>(kWriteStrip, destination, corners, load<uint32_t>(frame[0]));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D360, gfx_draw_line, game::gfx::gfx_draw_line)
VS2_GAME_FUNCTION(0x0C02DD90, gfx_emit_wide_line_four_vertices, game::gfx::gfx_emit_wide_line_four_vertices)
