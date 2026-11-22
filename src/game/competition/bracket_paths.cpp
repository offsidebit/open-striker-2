// The lines of the knockout bracket. A layout table (one per number of teams, see bracket_screen.cpp) holds, per
// round, two pointers - for the even and the odd cells - to lists of 20-byte pieces {x, y, width, height, ...} (signed
// words) ended by a piece whose x is not positive. Cells in the right half of the bracket draw the pieces mirrored
// about x = 641 / 2; each round's pieces are moved down by a per-pair offset in the first two rounds.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)

constexpr uint32_t kRoundBytes = 8;                 // two list pointers
constexpr uint32_t kPieceBytes = 20;
constexpr uint32_t kPieceX = 0, kPieceY = 4, kPieceWidth = 8, kPieceHeight = 12;
constexpr int32_t kMirrorEdge = 641;

// Vertical offsets (s16) per pair of cells: round 0 has four pairs per half, round 1 two (its table depends on the
// session's number of teams).
constexpr uint32_t kFirstRoundOffsets = 0x0C12E2D0;
constexpr uint32_t kSecondRoundOffsets = 0x0C12E2D8, kSecondRoundOffsetsEight = 0x0C12E2DC;
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628, kSessionTeams = 1;
constexpr int8_t kEightTeams = 8;
constexpr int32_t kFirstRoundHalf = 8, kSecondRoundHalf = 4, kThirdRoundHalf = 2, kLaterRoundHalf = 1;

// Pieces of a lit path use sprite 18747 at half size, the others sprite 17861 at an eighth.
constexpr uint32_t kLitSprite = 18747, kPlainSprite = 17861;
constexpr float kLitDivisor = 2.0f, kPlainDivisor = 8.0f;
constexpr float kLitDepth = 0x1.0385c4p-9f;         // 0.00198 (0x3B01C2E2)
constexpr float kPlainDepth = 0x1.04d55p-9f;        // 0.00199 (0x3B026AA8)

constexpr uint32_t kFrameBytes = 52;                // r8..r13, fr12..fr15, the return address and two local words

int32_t piece_word(uint32_t piece, uint32_t field) { return load<int32_t>(piece + field); }

// Sums that wrap at 32 bits like the original's.
int32_t wrapped(uint32_t value) { return static_cast<int32_t>(value); }
uint32_t u(int32_t value) { return static_cast<uint32_t>(value); }

int32_t mirrored_x(uint32_t piece) {
    return wrapped(u(kMirrorEdge) - u(piece_word(piece, kPieceX)) - u(piece_word(piece, kPieceWidth)));
}

}  // namespace

// bracket_draw_path @0C088FB8(round, cell, lit, layout, opacity): draws the path of `cell` in `round` - the pieces of the
// round's list for the cell's parity - at `opacity`, lit or plain. Cells from 8 >> round on (1 from round 3) are in
// the right half and drawn mirrored.
void draw_bracket_path(int32_t round, int32_t cell, uint32_t lit, uint32_t layout, float opacity) {
    const SavedCalleeSavedFloats savedFloats;   // the original saves and restores fr12..fr15
    const GuestFrame frame(kFrameBytes);
    const uint32_t lists = layout + kRoundBytes * static_cast<uint32_t>(round);
    const uint32_t pieces = cell % 2 == 0 ? load<uint32_t>(lists) : load<uint32_t>(lists + 4);

    int32_t offset;
    int32_t halfStart;
    if (round == 0) {
        offset = load<int16_t>(kFirstRoundOffsets + 2 * static_cast<uint32_t>(cell % 8 / 2));
        halfStart = kFirstRoundHalf;
    } else if (round == 1) {
        const bool eightTeams = load<int8_t>(load<uint32_t>(kSessionRecordPointer) + kSessionTeams) == kEightTeams;
        const uint32_t table = eightTeams ? kSecondRoundOffsetsEight : kSecondRoundOffsets;
        offset = load<int16_t>(table + 2 * static_cast<uint32_t>(cell % 4 / 2));
        halfStart = kSecondRoundHalf;
    } else {
        offset = 0;
        halfStart = round == 2 ? kThirdRoundHalf : kLaterRoundHalf;
    }
    const bool rightHalf = cell >= halfStart;

    for (uint32_t piece = pieces; piece_word(piece, kPieceX) > 0; piece += kPieceBytes) {
        const int32_t x = rightHalf ? mirrored_x(piece) : piece_word(piece, kPieceX);
        const float height = static_cast<float>(piece_word(piece, kPieceHeight));
        const float width = static_cast<float>(piece_word(piece, kPieceWidth));
        const float y = static_cast<float>(wrapped(u(piece_word(piece, kPieceY)) + u(offset)));
        if (lit != 0) {
            call_game(kDrawSpriteAlpha, kLitSprite, static_cast<float>(x), y, width / kLitDivisor,
                      height / kLitDivisor, kLitDepth, opacity);
        } else {
            call_game(kDrawSpriteAlpha, kPlainSprite, static_cast<float>(x), y, width / kPlainDivisor,
                      height / kPlainDivisor, kPlainDepth, opacity);
        }
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C088FB8, bracket_draw_path, game::competition::draw_bracket_path)