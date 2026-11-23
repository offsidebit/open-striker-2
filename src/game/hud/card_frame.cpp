// The frame of a side's player card: sprites on layer 0 in three columns (each
// as wide as layout entry 2026, frame 18410) and two rows (the lower one as
// far down as entry 2032, frame 18416, is tall), at x = 3 for the first side
// and ending at x = 77 for the second, 32 below the screen origin - the
// rectangles hud_clear_player_card (banners.cpp) clears.
//
// The pieces come in two mirrored sets. The first is used when the side's
// word at 0C25B73C is 2047, or is -2 while the other side's is 2047; the
// second otherwise. The match state's +0x10 picks the shape: in state 7 and
// in states other than 8 and 9 the full frame, whose last bottom piece
// depends (in state 7 only) on a byte of the side's team record; in states 8
// and 9 only the bottom row and the notch at the top right.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kScreenOriginY = 0x0C12251A;   // gd_status_second_word_get()
constexpr uint32_t kColumnEntry = kSpriteLayouts + 12156;   // entry 2026 (frame 18410): a column's width
constexpr uint32_t kRowEntry = kSpriteLayouts + 12192;      // entry 2032 (frame 18416): the top row's height
constexpr uint32_t kInnerEntry =
    kSpriteLayouts + 14232;    // entry 2372 (frame 18756): its +4 byte drops the inner pieces
constexpr uint32_t kSideStates = 0x0C25B73C;      // u32 per side

constexpr uint32_t kTopInner = 18758, kTopInnerMiddle = 18759, kTopRightNotch = 18415;

// One mirrored set of pieces (sprite frames) and the two x shifts that go with it.
struct CardPieces {
    int32_t topLeftShift, topMiddleShift;
    uint32_t topLeft, topMiddle;
    uint32_t bottomLeft, bottomMiddle, bottomRight;
    uint32_t bottomRightAlternate;   // the full frame's last piece (in state 7 only with the team byte at 3)
    uint32_t shortLeft, shortMiddle;  // the bottom row of states 8 and 9
};
constexpr CardPieces kFirstSet = {0, 0, 18757, 18756, 18413, 18419, 18410, 18408, 18411, 18417};
constexpr CardPieces kSecondSet = {1, -1, 18756, 18757, 18419, 18413, 18407, 18405, 18417, 18411};

void place(uint32_t x, uint32_t y, uint32_t sprite) { call_game<uint32_t>(kSpriteAlloc, 0u, x, y, sprite); }

}  // namespace

// hud_draw_card_frame: draws the player card frame of `sideArgument` (a byte, 0 or 1).
// The layout bytes are read again for every piece, as the original does.
void draw_card_frame(ContextPointer context, uint32_t sideArgument) {
    constexpr uint32_t kFirstX = 3, kSecondRight = 77, kColumns = 3, kTop = 32;
    constexpr uint32_t kNoState = 2047, kStateMinusTwo = 0xFFFFFFFE;
    constexpr int32_t kShapeTeamByte = 7, kShapeShortA = 8, kShapeShortB = 9;
    constexpr uint32_t kWorldBall = 14488;      // world: pointer to the ball's current sample (x at +8)
    constexpr uint32_t kTeamByteRight = 60, kTeamByteLeft = 61;   // team: s8 for the ball's half (x > 0 / not)
    constexpr int32_t kTeamByteAlternate = 3;
    const auto column_width = [] { return LayoutEntry(kColumnEntry).width(); };
    const auto bottom_y = [](uint32_t top) { return top + LayoutEntry(kRowEntry).height(); };

    // Saved r8..r13, pr and 52 bytes of locals.
    GuestFrame frame(80);
    const uint32_t innerDrop = LayoutEntry(kInnerEntry).width() + 1;
    const uint32_t side = sideArgument & 0xFF;
    // The second side's card ends at kSecondRight (kept to a byte, as the original stores it).
    const auto second_x = [] {
        const uint32_t width = static_cast<uint32_t>(LayoutEntry(kColumnEntry).width_signed());
        return static_cast<uint8_t>(kSecondRight - kColumns * width);
    };
    const uint32_t x0 = side == 0 ? kFirstX : second_x();
    const uint32_t y0 = static_cast<uint8_t>(call_game<uint32_t>(kScreenOriginY) + kTop);
    const auto side_state = [](uint32_t index) { return load<uint32_t>(kSideStates + 4 * index); };
    const uint32_t state = side_state(side);
    const bool firstSet = state == kNoState || (state == kStateMinusTwo && side_state(side ^ 1) == kNoState);
    const CardPieces& pieces = firstSet ? kFirstSet : kSecondSet;

    // The two right-hand bottom pieces: the top row's notch, then the corner.
    const auto right_end = [&](uint32_t corner) {
        place(x0 + 2 * column_width() - 1, y0, kTopRightNotch);
        place(x0 + 2 * column_width(), bottom_y(y0), corner);
    };

    const int32_t shape = HudMatchState(match::MatchContext(context).match_state()).substate();
    if (shape == kShapeShortA || shape == kShapeShortB) {
        place(x0, bottom_y(y0), pieces.shortLeft);
        place(x0 + column_width(), bottom_y(y0), pieces.shortMiddle);
        right_end(pieces.bottomRight);
        return;
    }

    const uint32_t innerY = innerDrop + y0;
    place(x0 + static_cast<uint32_t>(pieces.topLeftShift), y0, pieces.topLeft);
    place(x0 + 1, innerY, kTopInner);
    place(x0, bottom_y(y0), pieces.bottomLeft);
    place(x0 + column_width() + static_cast<uint32_t>(pieces.topMiddleShift) + 1, y0, pieces.topMiddle);
    place(x0 + column_width() + 1, innerY, kTopInnerMiddle);
    place(x0 + column_width(), bottom_y(y0), pieces.bottomMiddle);
    if (shape != kShapeTeamByte) {
        place(x0 + 2 * column_width(), bottom_y(y0), pieces.bottomRightAlternate);
        return;
    }

    // State 7: the team byte for the half of the pitch the ball is in.
    const uint32_t world = load<uint32_t>(context.address + 4);
    const float ballX = load<float>(load<uint32_t>(world + kWorldBall) + 8);
    const uint32_t team = match::MatchContext(context).team(side);
    const int32_t teamByte = ballX > 0.0f ? load<int8_t>(team + kTeamByteRight) : load<int8_t>(team + kTeamByteLeft);
    if (teamByte == kTeamByteAlternate) {
        place(x0 + 2 * column_width(), bottom_y(y0), pieces.bottomRightAlternate);
    } else {
        right_end(pieces.bottomRight);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EA27E, hud_draw_card_frame, game::hud::draw_card_frame)
