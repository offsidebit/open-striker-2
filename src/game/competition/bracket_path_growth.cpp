// A winner moving on in the knockout bracket: the lit path of its cell (the pieces of bracket_paths.cpp) grows piece
// by piece. The animation starts at frame 80 of the bracket screen's counter and lasts 80 frames, shared evenly by the
// pieces of the round; a piece being drawn grows from the cell's side of the bracket - horizontal pieces (the piece's
// byte +16 clear) from the left in the left half and from the right in the right half, vertical ones downwards for
// an even cell and upwards for an odd one.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)

constexpr uint32_t kRoundBytes = 8;  // two piece-list pointers per round: even cells, odd cells
constexpr uint32_t kPieceBytes = 20;
constexpr uint32_t kPieceX = 0, kPieceY = 4, kPieceWidth = 8, kPieceHeight = 12, kPieceVertical = 16;
constexpr int32_t kMirrorEdge = 641;

// Vertical offsets (s16) per pair of cells in the first two rounds (see bracket_paths.cpp).
constexpr uint32_t kFirstRoundOffsets = 0x0C12E2D0;
constexpr uint32_t kSecondRoundOffsets = 0x0C12E2D8, kSecondRoundOffsetsEight = 0x0C12E2DC;
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628, kSessionTeams = 1;
constexpr int8_t kFourTeams = 4, kEightTeams = 8;
constexpr int32_t kFirstRoundHalf = 8, kSecondRoundHalf = 4, kThirdRoundHalf = 2, kLaterRoundHalf = 1;

constexpr int32_t kStartFrame = 80, kGrowthFrames = 80;

constexpr uint32_t kLitSprite = 18747;
constexpr float kLitDivisor = 2.0f;  // the original's fldi1 + fadd
constexpr float kLitDepth = 0x1.0385c4p-9f;  // 0.00198 (0x3B01C2E2)
constexpr float kOpaque = 1.0f;

// r8..r13, fr12..fr15, the return address, MACL and three local words.
constexpr uint32_t kFrameBytes = 60;
constexpr uint32_t kPieceLoopHead = 0x0C0892C8;   // the piece loop (its safe point)

int32_t piece_word(uint32_t piece, uint32_t field) { return load<int32_t>(piece + field); }

// Sums that wrap at 32 bits like the original's.
int32_t wrapped(uint32_t value) { return static_cast<int32_t>(value); }
uint32_t u(int32_t value) { return static_cast<uint32_t>(value); }

}  // namespace

// bracket_draw_winner_path @0C0891A8(round, cell, frame, layout): draws the lit path of `cell` in `round` as far as it
// has grown at the bracket screen's `frame` (nothing before frame 80). The pieces already complete are drawn whole,
// the one growing at its share of its time slot, and the later ones not at all. The round has 3 pieces in round 0,
// 3 (eight teams) or 2 in round 1, 2 (four teams) or 1 in round 2, else 1.
void draw_winner_path(int32_t round, int32_t cell, int32_t frame, uint32_t layout) {
    const SavedMacl savedMacl;  // the original saves and restores MACL ...
    const SavedCalleeSavedFloats savedFloats;  // ... and fr12..fr15
    const GuestFrame guestFrame(kFrameBytes);
    const int32_t elapsed = frame - kStartFrame;
    if (elapsed < 0) return;

    const uint32_t lists = layout + kRoundBytes * static_cast<uint32_t>(round);
    const uint32_t pieces = cell % 2 == 0 ? load<uint32_t>(lists) : load<uint32_t>(lists + 4);
    int32_t offset = 0, pieceCount, halfStart;
    if (round == 0) {
        offset = load<int16_t>(kFirstRoundOffsets + 2 * static_cast<uint32_t>(cell % 8 / 2));
        pieceCount = 3;
        halfStart = kFirstRoundHalf;
    } else if (round == 1) {
        const bool eightTeams = load<int8_t>(load<uint32_t>(kSessionRecordPointer) + kSessionTeams) == kEightTeams;
        const uint32_t table = eightTeams ? kSecondRoundOffsetsEight : kSecondRoundOffsets;
        offset = load<int16_t>(table + 2 * static_cast<uint32_t>(cell % 4 / 2));
        pieceCount = eightTeams ? 3 : 2;
        halfStart = kSecondRoundHalf;
    } else if (round == 2) {
        const bool fourTeams = load<int8_t>(load<uint32_t>(kSessionRecordPointer) + kSessionTeams) == kFourTeams;
        pieceCount = fourTeams ? 2 : 1;
        halfStart = kThirdRoundHalf;
    } else {
        pieceCount = 1;
        halfStart = kLaterRoundHalf;
    }
    const bool rightHalf = cell >= halfStart;
    const bool oddCell = cell % 2 != 0;

    const int32_t slotFrames = game_div(kGrowthFrames, pieceCount);  // math_div_int
    for (int32_t index = 0; index < pieceCount; ++index) {
        const float progress = static_cast<float>(game_mod(elapsed, slotFrames)) / static_cast<float>(slotFrames);
        const uint32_t piece = pieces + kPieceBytes * static_cast<uint32_t>(index);
        float y = static_cast<float>(wrapped(u(piece_word(piece, kPieceY)) + u(offset)));
        float width = static_cast<float>(piece_word(piece, kPieceWidth));
        float height = static_cast<float>(piece_word(piece, kPieceHeight));
        const int32_t left =
            rightHalf ? wrapped(u(kMirrorEdge) - u(piece_word(piece, kPieceX)) - u(piece_word(piece, kPieceWidth)))
                      : piece_word(piece, kPieceX);
        float x = static_cast<float>(left);
        const bool complete = elapsed > static_cast<int32_t>(multiply_32(u(slotFrames), u(index + 1)));
        if (!complete) {
            const bool vertical = load<int8_t>(piece + kPieceVertical) != 0;
            if (!vertical) {
                const float full = width;
                width = width * progress;
                if (rightHalf) x = x + (full - width);
            } else {
                const float full = height;
                height = height * progress;
                if (oddCell) y = y + (full - height);
            }
        }
        call_game(kDrawSpriteAlpha, kLitSprite, x, y, width / kLitDivisor, height / kLitDivisor, kLitDepth, kOpaque);
        if (!complete) break;  // the pieces after the growing one are not drawn yet
        if (index + 1 < pieceCount) loop_back_edge(kPieceLoopHead);
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0891A8, bracket_draw_winner_path, game::competition::draw_winner_path)
