// Emitting one software-projected line (pitch markings, debug lines) as thin quads: the segment between two
// projected points is cut into pieces of about the line segment length, each emitted as a four-vertex strip by
// one of the ta_emit_line_seg variants (the first piece, the middle ones, the last one), or as a single quad when
// it is short.
//
// Under --widescreen both points are moved by the viewport origin first (see display.h).
#include <cmath>

#include "abi.h"
#include "display.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSegmentLength = 0x0C18A930;   // float: screen length of one piece
constexpr uint32_t kLineWidth = 0x0C18A934;       // float: width of the line

// The step between pieces and the two ends of the current piece (x, y, z floats each).
constexpr uint32_t kViewportOffsetX = 0x0C18A8BC;
constexpr uint32_t kStep = 0x0C1B1710;
constexpr uint32_t kPieceStart = 0x0C1B171C, kPieceEnd = 0x0C1B1728;

// The point records: projected x, y and a depth value that the line code replaces by its reciprocal.
constexpr uint32_t kX = 0, kY = 4, kZ = 8;

// ta_emit_line_seg_*(queue, p, q, value, a, b): one piece, from its end p to its start q, with the half-width
// offsets (a, b). The variants differ in which ends are extended (draw_misc.cpp).
constexpr uint32_t kEmitFirstPiece = 0x0C02DD00;    // ta_emit_line_seg_first_piece
constexpr uint32_t kEmitMiddlePiece = 0x0C02DC80;   // ta_emit_line_seg_middle_piece
constexpr uint32_t kEmitLastPiece = 0x0C02DC00;     // ta_emit_line_seg_last_piece
constexpr uint32_t kEmitWholeLine = 0x0C02DB70;     // ta_emit_line_seg_whole
constexpr uint32_t kEmitPoint = 0x0C02DD90;         // (queue, point, value, half width): a zero-length line
constexpr uint32_t kPieceLoop = 0x0C02DF5E;         // the original's loop over the middle pieces

constexpr uint32_t kPieceBytes = 128;   // four 32-byte TA vertices per piece

// Moves both ends of the current piece one step on.
void advance_piece() {
    for (const uint32_t axis : {kX, kY, kZ}) {
        const float step = load<float>(kStep + axis);
        store<float>(kPieceStart + axis, load<float>(kPieceStart + axis) + step);
        store<float>(kPieceEnd + axis, load<float>(kPieceEnd + axis) + load<float>(kStep + axis));
    }
}

int32_t magnitude(int32_t value) { return value < 0 ? static_cast<int32_t>(0u - static_cast<uint32_t>(value)) : value; }

}  // namespace

// Emits the line from `start` to `end` (point records) into the store queue at `queue`, each vertex with the word
// at `value`. Returns the queue address after the last piece. The points' depth values are replaced by their
// reciprocals (except for a zero-length line, emitted as a single point quad at the end with the smaller depth).
uint32_t emit_line(uint32_t queue, uint32_t start, uint32_t end, uint32_t value) {
    vector_unit::require_single_moves("gfx_emit_line entered with FPSCR.SZ=1");
    constexpr uint32_t kFrameBytes = 36;   // six saved registers, two saved floats and pr
    constexpr float kHalf = 0.5f;
    GuestFrame frame(kFrameBytes);
    // gfx_begin_lines puts the screen centre at width/2 and ignores the viewport origin x0 (0 on the Dreamcast); its
    // clip bounds are right, only the final position is off by x0.
    if (display_is_wide()) {
        const float x0 = load<float>(kViewportOffsetX);
        for (const uint32_t point : {start, end}) store<float>(point + kX, load<float>(point + kX) + x0);
    }

    const float dx = load<float>(start + kX) - load<float>(end + kX);
    const float dy = load<float>(start + kY) - load<float>(end + kY);
    const float lengthSquared = dx * dx + dy * dy;
    const float halfWidth = load<float>(kLineWidth) * kHalf;
    if (lengthSquared == 0.0f) {
        const uint32_t point = load<float>(start + kZ) > load<float>(end + kZ) ? end : start;
        call_game(kEmitPoint, queue, point, value, halfWidth);
        return queue + kPieceBytes;
    }

    // Half-width offsets along the line's direction, and the number of pieces: the smaller of |dx| and |dy| in
    // segment lengths (so a line along an axis is one piece).
    const float scale = 1.0f / std::sqrt(lengthSquared) * halfWidth;
    const float offsetX = dx * scale, offsetY = dy * scale;
    const float perSegment = 1.0f / load<float>(kSegmentLength);
    const int32_t piecesX = magnitude(static_cast<int32_t>(op_ftrc(perSegment * dx)));
    const int32_t piecesY = magnitude(static_cast<int32_t>(op_ftrc(perSegment * dy)));
    const int32_t pieces = piecesX >= piecesY ? piecesY : piecesX;
    store<float>(start + kZ, 1.0f / load<float>(start + kZ));
    store<float>(end + kZ, 1.0f / load<float>(end + kZ));

    if (!(pieces > 1)) {
        call_game(kEmitWholeLine, queue, start, end, value, offsetX, offsetY);
        return queue + kPieceBytes;
    }

    // The pieces run from `end` towards `start`.
    const float inversePieces = 1.0f / static_cast<float>(pieces);
    store<float>(kStep + kX, inversePieces * dx);
    store<float>(kStep + kY, inversePieces * dy);
    store<float>(kStep + kZ, (load<float>(start + kZ) - load<float>(end + kZ)) * inversePieces);
    for (const uint32_t axis : {kX, kY, kZ}) {
        store<float>(kPieceStart + axis, load<float>(end + axis));
        store<float>(kPieceEnd + axis, load<float>(kPieceStart + axis) + load<float>(kStep + axis));
    }
    call_game(kEmitFirstPiece, queue, kPieceEnd, kPieceStart, value, offsetX, offsetY);
    queue += kPieceBytes;

    const int32_t lastPiece = pieces - 1;
    int32_t piece = 1;
    if (!(piece >= lastPiece)) {
        for (;;) {
            advance_piece();
            call_game(kEmitMiddlePiece, queue, kPieceEnd, kPieceStart, value, offsetX, offsetY);
            ++piece;
            queue += kPieceBytes;
            if (piece >= lastPiece) break;
            loop_back_edge(kPieceLoop);
        }
    }
    advance_piece();
    call_game(kEmitLastPiece, queue, kPieceEnd, kPieceStart, value, offsetX, offsetY);
    return queue + kPieceBytes;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02DE10, gfx_emit_line, game::gfx::emit_line)
