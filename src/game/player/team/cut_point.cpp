// A point where a team's line meets the segment between two world reference values, and the nearest team member to
// it. The game meaning of the line and the point is not established.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDistanceToPoint = 0x0C100308;     // player_distance_to_point(team, 3, x, z) -> float
constexpr uint32_t kSegmentIntersection = 0x0C109D98; // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0
constexpr uint32_t kFindNearest = 0x0C0E1B1A;         // team_find_nearest_excl1(side, excluded, 1, x, z)

// Team record fields.
constexpr uint32_t kOtherSide = 1;              // s8
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8 modes
constexpr uint32_t kLaneWidths = 64;            // floats indexed by the side flag
constexpr uint32_t kGoalLine = 76;              // float
constexpr uint32_t kSlotFlags = 720;            // 4 bytes per side; byte +3 is tested
constexpr uint32_t kLevel = 731;                // s8; 3 is required
constexpr uint32_t kAimX = 744;                 // float: x of the second segment's far end
constexpr uint32_t kActiveSlot = 776;           // word
constexpr uint32_t kLineX = 868, kLineXHeld = 876;  // floats
constexpr uint32_t kHolder = 872;               // word: player index, -2 = none

constexpr uint32_t kStateBlocked = 152, kStateHolder = 80;  // words of the match state
constexpr uint32_t kWorldReferenceA = 14488, kWorldReferenceB = 14492;  // pointers: records with x +8, z +16
constexpr uint32_t kWorldLimitX = 14692, kWorldLimitZ = 14696;           // floats

}  // namespace

// For a side whose level (+731) is 3, whose slot flag is set and while the match state's +152 is clear: when the
// second world reference point is farther from the team than the first, picks an x on the team's line (+876 when
// there is no holder or the state's holder is the team's, else the first reference's x or +868 by mode 3), moves it
// by 4 goal-line units and caps it at 47.06 goal-line units (mode 3), intersects the segment (x, 34)-(x, -34) with the
// segment from the world point (+14692, +14696) to (+744, lane width * 2.785) and, when they meet, stores the
// nearest team member to that point (excluding the active slot) and the point itself into `out` (word, float, float).
void team_cut_point(uint32_t out, uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // r12, r13, fr15, pr and 24 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalSide = 12;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    store<uint8_t>(frame[kLocalSide], static_cast<uint8_t>(side));
    const uint8_t sideIndex = load<uint8_t>(frame[kLocalSide]);
    const uint32_t team = ctx.team(sideIndex);
    if (load<int8_t>(team + kLevel) != 3) return;
    const int32_t otherSide = load<int8_t>(team + kOtherSide);
    if (load<int8_t>(team + kSlotFlags + 4 * static_cast<uint32_t>(otherSide) + 3) == 0) return;
    if (load<uint32_t>(ctx.state() + kStateBlocked) != 0) return;

    const uint32_t referenceA = load<uint32_t>(ctx.world() + kWorldReferenceA);
    const float distanceA =
        call_game<float>(kDistanceToPoint, team, 3, load<float>(referenceA + 8), load<float>(referenceA + 16));
    const uint32_t referenceB = load<uint32_t>(ctx.world() + kWorldReferenceB);
    const float distanceB =
        call_game<float>(kDistanceToPoint, team, 3, load<float>(referenceB + 8), load<float>(referenceB + 16));
    if (!(distanceB > distanceA)) return;

    const float cap = load<float>(team + kGoalLine) * float_from_bits(0x423C3D70);  // 47.059998
    const uint32_t holder = load<uint32_t>(team + kHolder);
    float x;
    if (static_cast<int32_t>(holder) == -2 || holder == load<uint32_t>(ctx.state() + kStateHolder)) {
        x = load<float>(team + kLineXHeld);
    } else {
        const float lineX = load<float>(team + kLineX);
        const float referenceX = load<float>(load<uint32_t>(ctx.world() + kWorldReferenceA) + 8);
        if (load<int8_t>(team + (referenceX > lineX ? kModeAhead : kModeBehind)) == 3) {
            x = load<float>(load<uint32_t>(ctx.world() + kWorldReferenceA) + 8);
        } else {
            x = load<float>(team + kLineX);
        }
    }
    x = 4.0f * load<float>(team + kGoalLine) + x;
    if (load<int8_t>(team + (x > cap ? kModeAhead : kModeBehind)) == 3) x = cap;

    const uint32_t world = ctx.world();
    const float limitZ = load<float>(world + kWorldLimitZ);
    const int32_t flag = load<int8_t>(team + (limitZ > 0.0f ? kSideFlagPositive : kSideFlagNegative));
    const float aimX = load<float>(team + kAimX);
    const float lane =
        load<float>(team + kLaneWidths + 4 * static_cast<uint32_t>(flag)) * float_from_bits(0x40323D70);  // 2.7849998
    const int32_t meets = call_game<int32_t>(kSegmentIntersection, frame[kLocalX], frame[kLocalZ], x, 34.0f, x, -34.0f,
                                             load<float>(world + kWorldLimitX), limitZ, aimX, lane);
    if (meets == 0) return;

    const uint32_t nearest = call_game<uint32_t>(kFindNearest, static_cast<uint32_t>(load<uint8_t>(frame[kLocalSide])),
                                                 load<uint32_t>(team + kActiveSlot), 1, load<float>(frame[kLocalX]),
                                                 load<float>(frame[kLocalZ]));
    store<uint32_t>(out, nearest);
    store<float>(out + 4, load<float>(frame[kLocalX]));
    store<float>(out + 8, load<float>(frame[kLocalZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C105A2C, team_cut_point, game::player::team_cut_point)
