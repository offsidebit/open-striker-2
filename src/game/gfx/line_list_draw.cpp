// Drawing a line list: polylines in world space, transformed by the current matrix, clipped against the near plane
// and the screen, projected and emitted as thin polygons (pitch markings and debug lines).
//
// A list is a sequence of polylines, each a header {segment count, colour word} followed by count + 1 points of
// three floats; a zero count ends the list.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kLineMatrix = 0x0C18A938;          // the matrix pushed for the line pass
constexpr uint32_t kViewMatrixStack = 0x0C1AD32C;     // +8: the matrix the lines are post-multiplied with
constexpr uint32_t kCameraMatrixStack = 0x0C1AD320;   // +8: the second one (flag bit 1)
constexpr uint32_t kMatrixOffset = 8;
constexpr uint32_t kHalfWidth = 0x0C1B1700;           // screen centre: + width / 2 (gfx_begin_lines)
constexpr uint32_t kHalfHeight = 0x0C1B1704;          // + height / 2
constexpr uint32_t kListHeads = 0x0C20F398;           // pointer to the two display-list head words

constexpr uint32_t kUseCameraMatrix = 2;              // flag bit 1: also post-multiply the camera matrix
constexpr uint32_t kSecondList = 1;                   // flag bit 0: the second display list (its head at +8)
constexpr uint32_t kPointBytes = 12;
constexpr uint32_t kHeadFlagBits = 0xFC000000, kHeadQueueBits = 0x03FFFFFF;

// The original's frame: six saved registers and pr (28 bytes) over 36 bytes of locals - the colour word at +0, the
// transformed end point at +4 and the start point at +20 (x, y, z, w).
constexpr uint32_t kFrameBytes = 64;
constexpr uint32_t kColour = 0, kEnd = 4, kStart = 20;
constexpr uint32_t kX = 0, kY = 4, kW = 8;

// x, y of the point at `point` (homogeneous x, y, w) to screen coordinates, as the original's fdiv and two fmac do.
void project(uint32_t point) {
    const float inverseW = 1.0f / load<float>(point + kW);
    store<float>(point + kX, inverseW * load<float>(point + kX) + load<float>(kHalfWidth));
    store<float>(point + kY, inverseW * load<float>(point + kY) + load<float>(kHalfHeight));
}

}  // namespace

// Draws the line list at `list` into display list `flags & 1`, and stores the emitted queue position in that list's
// head word (its top six bits are kept). Returns 1.
uint32_t gfx_draw_line_list(uint32_t list, uint32_t flags) {
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[60], g_cpu.r[14]);
    store<uint32_t>(frame[56], g_cpu.r[13]);
    store<uint32_t>(frame[52], g_cpu.r[12]);
    store<uint32_t>(frame[48], g_cpu.r[11]);
    store<uint32_t>(frame[44], g_cpu.r[10]);
    store<uint32_t>(frame[40], g_cpu.r[9]);
    store<uint32_t>(frame[36], g_cpu.pr);

    uint32_t queue = call::gfx_begin_lines(flags);
    call::gfx_mtx_push(kLineMatrix);
    call::gfx_mtx_post_multiply(load<uint32_t>(kViewMatrixStack + kMatrixOffset));
    if (flags & kUseCameraMatrix) call::gfx_mtx_post_multiply(load<uint32_t>(kCameraMatrixStack + kMatrixOffset));
    call::gfx_draw_lines_default();

    const uint32_t start = frame[kStart], end = frame[kEnd];
    for (;;) {
        if (load<uint32_t>(list) == 0) break;
        loop_back_edge(0x0C02D580);
        const uint32_t segments = load<uint32_t>(list);
        store<uint32_t>(frame[kColour], load<uint32_t>(list + 4));
        list += 8;
        for (uint32_t segment = 0;;) {
            if (segment >= segments) break;
            loop_back_edge(0x0C02D5E0);
            call::gfx_mtx_transform_point(list, start);
            call::gfx_mtx_transform_point(list + kPointBytes, end);
            if (call::gfx_clip_line_near(start, end) != 0 && call::gfx_clip_line(start, end) != 0) {
                project(start);
                project(end);
                queue = call::gfx_emit_line(queue, start, end, frame[kColour]);
            }
            ++segment;
            list += kPointBytes;
        }
        list += kPointBytes;   // the polyline's last point
    }
    call::gfx_mtx_pop(1u);

    const uint32_t heads = load<uint32_t>(kListHeads);
    const uint32_t head = (flags & kSecondList) ? heads + 8 : heads;
    store<uint32_t>(head, (load<uint32_t>(head) & kHeadFlagBits) | (queue & kHeadQueueBits));
    return 1;
}

// The same for the second display list (the original branches into gfx_draw_line_list with flags = 1).
uint32_t gfx_draw_line_list_mod(uint32_t list) { return gfx_draw_line_list(list, kSecondList); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D540, gfx_draw_line_list, game::gfx::gfx_draw_line_list)
VS2_GAME_FUNCTION(0x0C02D3C0, gfx_draw_line_list_mod, game::gfx::gfx_draw_line_list_mod)
