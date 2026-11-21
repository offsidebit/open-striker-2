// The support players of a team's selection record: two team-mates sent to points deep along the team's direction
// near the touchlines, and a third one to a point between them (or to an alternative point), all chosen around the
// player in the team's active slot.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;   // player_ai_pick_target_point(player): fills the AI's +0x240
constexpr uint32_t kClassifyPoint = 0x0C100564;     // player_classify_point(team, x, z) -> one class bit
constexpr uint32_t kNearestExcl1 = 0x0C0E1B1A;      // team_find_nearest_excl1(side, excluded, offset, x, z)
constexpr uint32_t kNearestExcl2 = 0x0C0E1BA8;      // team_find_nearest_excl2(side, first, second, offset, x, z)
constexpr uint32_t kNearestExcluding = 0x0C0E1C2E;  // team_nearest_member_excluding(side, first, second, third,
                                                    //   x, z; pushed: fourth, offset)

// Selection record (filled for the team dispatcher): three support players with their points.
constexpr uint32_t kSupportNumbers = 12;  // three words: player numbers
constexpr uint32_t kSupportX = 24;        // three floats
constexpr uint32_t kSupportZ = 36;        // three floats
constexpr uint32_t kThirdSupport = 8;     // byte offset of the third entry in each array

// Team record.
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8, chosen by the sign of a z
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8 modes, chosen by an x against a line
constexpr uint32_t kLaneWidths = 64;   // two floats, indexed by the side flag
constexpr uint32_t kDirection = 72;    // float: +1 or -1, the direction the team attacks
constexpr uint32_t kActiveSlot = 776;  // word: player number

// Player and AI records.
constexpr uint32_t kPlayerNumber = 12;  // s8
constexpr uint32_t kPlayerActive = 13;  // s8: nothing is chosen while it is 0
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiFlags = 0xB4;     // word: bits 2-3 mark a player that is busy
constexpr uint32_t kAiTargetX = 0x240, kAiTargetZ = 0x244;

// Match state and world.
constexpr uint32_t kStateMode = 0xD8;  // word: 0, 1 or other
constexpr uint32_t kWorldBallOwner = 14504;  // word: player number
constexpr uint32_t kWorldBallX = 14692, kWorldBallZ = 14696;

constexpr int32_t kNone = -2;
constexpr uint32_t kBusyFlags = 0x0C;
constexpr int32_t kClassWide = 0x10, kClassFlank = 0x0C;  // player_classify_point bits
constexpr int8_t kModeTwo = 2, kModeThree = 3;

// Distances along the team's direction (multiplied by +-1) and across the pitch (multiplied by a lane width).
const float kFlankTargetZ = 0x1.233332p+3f;  // 9.1 (0x41119999): |z| beyond which a flank target counts
const float kDeepX = 0x1.787ae0p+5f;         // 47.06 (0x423C3D70)
constexpr float kDeepWidthScale = 5.785f;    // 0x40B91EB8
constexpr float kWideX = 51.375f;            // 0x424D8000
const float kWideWidthScale = 0x1.a47ae0p+1f;  // 3.285 (0x40523D70)
constexpr float kAheadLine = 40.07f;         // 0x422047AE
constexpr float kAheadLineInside = 38.07f;   // 0x421847AE
const float kMiddleX = 0x1.587ae0p+5f;       // 43.06 (0x422C3D70)
constexpr float kAlternativeX = 34.07f;      // 0x420847AE
const float kAlternativeWidthScale = 0x1.633332p+3f;  // 11.1 (0x41319999)
constexpr float kNearestLine = 41.5f;        // 0x42260000

}  // namespace

// Chooses the three support players of a side (+12/+16/+20 of `selection`, points at +24.. and +36..) around the
// player in the team's active slot (+776), whose AI target point (player_ai_pick_target_point) is classified first:
// outside state mode 1 nothing happens unless the class has bit 0x10, or bits 0x0C with the target more than 9.1 off
// the centre line.
//  * Two lane points, one per touchline: the "deep" one at 47.06 along the team's direction and 5.785 times one lane
//    width, the "wide" one at 51.375 and 3.285 times the other (which width goes where follows the side flag picked
//    by the ball's z). Each gets the nearest free team-mate (team_find_nearest_excl2, the second excluding the
//    first); the deep point is served first and stored first when the ball is ahead of the team's line (mode 3 past
//    40.07, or mode 2 past 38.07 for a class without bit 0x10), otherwise the wide one.
//  * In state mode 1, or in mode 2 past the 40.07 line, the third support is the nearest team-mate excluding the two
//    (team_nearest_member_excluding) at the middle point (43.06, the wide width); outside state mode 0 it is sent to
//    the alternative point (34.07, 11.1 times a lane width by the ball owner's side) instead when that is no farther
//    and the player is not busy.
//  * Unless that alternative was taken, a busy third support stops here. Otherwise the team-mate nearest to the
//    middle point (team_find_nearest_excl1), when it is one of the two lane supports and in mode 3 past 41.5, has its
//    point moved to the middle point if that is nearer to it.
void team_choose_support_players(uint32_t selection, uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 60;  // r8-r13, fr12-fr15, pr and 16 bytes of locals
    constexpr uint32_t kLocalAlternative = 0, kLocalSide = 4, kLocalWideWidth = 8, kLocalDeepWidth = 12;
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    store<uint8_t>(frame[kLocalSide], static_cast<uint8_t>(side));
    const uint8_t sideIndex = load<uint8_t>(frame[kLocalSide]);
    const uint32_t team = ctx.team(sideIndex);
    const uint32_t holder = ctx.player(load<int32_t>(team + kActiveSlot));
    const uint32_t holderAi = load<uint32_t>(holder + kPlayerAi);
    store<uint32_t>(frame[kLocalAlternative], 0);
    if (load<int8_t>(holder + kPlayerActive) == 0) return;

    call_game(kPickTargetPoint, holder);
    const float targetX = load<float>(holderAi + kAiTargetX);
    const float targetZ = load<float>(holderAi + kAiTargetZ);
    const int32_t pointClass = call_game<int32_t>(kClassifyPoint, team, targetX, targetZ);
    const auto stateMode = [&] { return load<int32_t>(ctx.state() + kStateMode); };
    if (stateMode() != 1 && (pointClass & kClassWide) == 0) {
        if ((pointClass & kClassFlank) == 0) return;
        if (!(std::fabs(targetZ) > kFlankTargetZ)) return;
    }

    // The team's mode for an x against a line `distance` along its direction.
    const auto modeAt = [&](float x, float distance) {
        const float line = load<float>(team + kDirection) * distance;
        return load<int8_t>(team + (x > line ? kModeAhead : kModeBehind));
    };
    const auto ballModeAt = [&](float distance) {
        const float line = load<float>(team + kDirection) * distance;
        const float ballX = load<float>(ctx.world() + kWorldBallX);
        return load<int8_t>(team + (ballX > line ? kModeAhead : kModeBehind));
    };

    const float ballZ = load<float>(ctx.world() + kWorldBallZ);
    if (load<int8_t>(team + (ballZ > 0.0f ? kSideFlagPositive : kSideFlagNegative)) == 0) {
        store<float>(frame[kLocalWideWidth], load<float>(team + kLaneWidths));
        store<float>(frame[kLocalDeepWidth], load<float>(team + kLaneWidths + 4));
    } else {
        store<float>(frame[kLocalWideWidth], load<float>(team + kLaneWidths + 4));
        store<float>(frame[kLocalDeepWidth], load<float>(team + kLaneWidths));
    }
    const float wideZ = load<float>(frame[kLocalWideWidth]) * kWideWidthScale;
    const float deepZ = load<float>(frame[kLocalDeepWidth]) * kDeepWidthScale;
    const float direction = load<float>(team + kDirection);
    const float wideX = direction * kWideX;
    const float deepX = direction * kDeepX;
    const bool inside = (pointClass & kClassWide) == 0;
    const int32_t holderNumber = stateMode() == 0 ? load<int8_t>(holder + kPlayerNumber) : kNone;

    const bool deepFirst = inside ? ballModeAt(kAheadLineInside) == kModeTwo : ballModeAt(kAheadLine) == kModeThree;
    int32_t deepNumber, wideNumber;
    const auto storeSupport = [&](uint32_t entry, int32_t number, float x, float z) {
        store<int32_t>(selection + kSupportNumbers + entry, number);
        store<float>(selection + kSupportX + entry, x);
        store<float>(selection + kSupportZ + entry, z);
    };
    if (deepFirst) {
        deepNumber = call_game<int32_t>(kNearestExcl2, sideIndex, holderNumber, kNone, 1, deepX, deepZ);
        wideNumber = call_game<int32_t>(kNearestExcl2, sideIndex, holderNumber, deepNumber, 1, wideX, wideZ);
        storeSupport(0, deepNumber, deepX, deepZ);
        storeSupport(4, wideNumber, wideX, wideZ);
    } else {
        wideNumber = call_game<int32_t>(kNearestExcl2, sideIndex, holderNumber, kNone, 1, wideX, wideZ);
        deepNumber = call_game<int32_t>(kNearestExcl2, sideIndex, holderNumber, wideNumber, 1, deepX, deepZ);
        storeSupport(0, wideNumber, wideX, wideZ);
        storeSupport(4, deepNumber, deepX, deepZ);
    }

    // The middle point's z is the wide lane width itself (the original scales it by 1).
    const float middleZ = load<float>(frame[kLocalWideWidth]) * 1.0f;
    if (stateMode() == 1 || ballModeAt(kAheadLine) == kModeTwo) {
        const float middleX = load<float>(team + kDirection) * kMiddleX;
        int32_t third;
        {
            const PushedWords pushed{1, static_cast<uint32_t>(kNone)};
            third = call_game<int32_t>(kNearestExcluding, sideIndex, holderNumber, wideNumber, deepNumber, middleX,
                                       middleZ);
        }
        const uint32_t thirdPlayer = ctx.player(third);
        const uint32_t thirdAi = load<uint32_t>(thirdPlayer + kPlayerAi);
        const float middleDistance = planar_distance(load<float>(thirdPlayer + kPlayerX) - middleX,
                                                     load<float>(thirdPlayer + kPlayerZ) - middleZ);
        const float alternativeX = load<float>(team + kDirection) * kAlternativeX;
        float alternativeWidth;
        if (stateMode() == 0) {
            alternativeWidth = load<float>(frame[kLocalDeepWidth]);
        } else {
            const uint32_t owner = ctx.player(load<int32_t>(ctx.world() + kWorldBallOwner));
            const bool positive = load<float>(owner + kPlayerZ) > 0.0f;
            const int8_t flag = load<int8_t>(team + (positive ? kSideFlagPositive : kSideFlagNegative));
            alternativeWidth = load<float>(team + kLaneWidths + (flag == 0 ? 4 : 0));
        }
        const float alternativeZ = alternativeWidth * kAlternativeWidthScale;
        const float alternativeDistance = planar_distance(load<float>(thirdPlayer + kPlayerX) - alternativeX,
                                                          load<float>(thirdPlayer + kPlayerZ) - alternativeZ);
        const bool useAlternative = stateMode() != 0 && !(alternativeDistance > middleDistance) &&
                                    (load<uint32_t>(thirdAi + kAiFlags) & kBusyFlags) == 0;
        store<int32_t>(selection + kSupportNumbers + kThirdSupport, third);
        if (useAlternative) {
            store<float>(selection + kSupportX + kThirdSupport, alternativeX);
            store<float>(selection + kSupportZ + kThirdSupport, alternativeZ);
            store<uint32_t>(frame[kLocalAlternative], 1);
        } else {
            store<float>(selection + kSupportX + kThirdSupport, middleX);
            store<float>(selection + kSupportZ + kThirdSupport, middleZ);
        }
    }

    if (load<uint32_t>(frame[kLocalAlternative]) != 1 &&
        load<int32_t>(selection + kSupportNumbers + kThirdSupport) != kNone) {
        const uint32_t thirdPlayer = ctx.player(load<int32_t>(selection + kSupportNumbers + kThirdSupport));
        if ((load<uint32_t>(load<uint32_t>(thirdPlayer + kPlayerAi) + kAiFlags) & kBusyFlags) != 0) return;
    }

    const float middleX = load<float>(team + kDirection) * kMiddleX;
    const int32_t nearest = call_game<int32_t>(kNearestExcl1, sideIndex, holderNumber, 1, middleX, middleZ);
    const uint32_t nearestPlayer = ctx.player(nearest);
    if (nearest != load<int32_t>(selection + kSupportNumbers) &&
        nearest != load<int32_t>(selection + kSupportNumbers + 4)) {
        return;
    }
    const float nearestX = load<float>(nearestPlayer + kPlayerX);
    if (modeAt(nearestX, kNearestLine) != kModeThree) return;

    const uint32_t entry = nearest == load<int32_t>(selection + kSupportNumbers) ? 0 : 4;
    const float middleDistance = planar_distance(load<float>(nearestPlayer + kPlayerX) - middleX,
                                                 load<float>(nearestPlayer + kPlayerZ) - middleZ);
    store<uint32_t>(frame[kLocalAlternative], entry);
    const float supportDistance =
        planar_distance(load<float>(nearestPlayer + kPlayerX) - load<float>(selection + kSupportX + entry),
                        load<float>(nearestPlayer + kPlayerZ) - load<float>(selection + kSupportZ + entry));
    if (supportDistance > middleDistance) {
        store<float>(selection + kSupportX + entry, middleX);
        store<float>(selection + kSupportZ + entry, middleZ);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C105CBC, team_choose_support_players, game::player::team_choose_support_players)
