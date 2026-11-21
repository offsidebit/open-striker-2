// The preference between two players of the match (by index): which of them should take the play. Callers pass a
// candidate and the current choice and keep whichever comes back.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRoleCheck = 0x0C0E4B7C;          // player_role_check_0x11(player) -> 0 / 1
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;    // player_ai_pick_target_point(player)
constexpr uint32_t kClassifyPoseFlags = 0x0C0E16C0;  // player_classify_pose_flags(side, &limit) -> code, 0 none
constexpr uint32_t kMapCellFlags = 0x0C0E17F2;       // map_cell_flags_at(side, cell) -> s8

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;          // s8
constexpr uint32_t kPlayerTeamPosition = 13;  // s8: index within the team, 0 for its first player
constexpr uint32_t kPlayerTeam = 14;          // s8: the team side
constexpr uint32_t kPlayerOwner = 3328;       // pointer: the player's AI record

// Fields of the AI record.
constexpr uint32_t kOwnerUseOwnPoints = 236;  // u8: 1 while the record works from its own points
constexpr uint32_t kOwnerFrames = 584;        // word: frames to the picked target point
constexpr uint32_t kOwnerTargetDistance592 = 592;  // float: distance to the picked target point
constexpr uint32_t kOwnerCell = 596;          // word: map cell of the picked target point
constexpr uint32_t kOwnerRank = 852;          // word
constexpr uint32_t kOwnerTargetDistance = 544;  // float

constexpr uint32_t kContextIndexRecord = 16;  // pointer: word +16 is a player index
constexpr uint32_t kWorldFocusSlot = 14504;   // word of the world: a player index
constexpr uint32_t kWorldFocusRecord = 15496;  // pointer of the world: an action record (u8 +16, u8 +17)

}  // namespace

// player_pick_pair_best @0C0E41D4: `a` or `b`, the one to prefer. In order:
//  * the same player, or a player of the same side that works from its own points and is the one the context's
//    index record names, wins at once;
//  * a player passing the role check against one failing it wins;
//  * when both work from their own points, the lower rank word (+852) wins, then the nearer target (+544), ties
//    going to `b`;
//  * otherwise both pick their target points, and the fewer frames to it (+584) win, ties going to the nearer
//    (+592) - unless, between two field players of one side and outside the world's action kinds 30 / 7, one of
//    them is ahead by frames but more than 4.8 away (and not the world's focus): then, when the pose code of the side
//    is set, each whose target cell matches the side's cell has its frames scaled by 0.95, and the frame gap times
//    0.01 is weighed against the distance gap instead.
int32_t player_pick_pair_best(int32_t a, int32_t b, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 68;  // six registers, fr12..fr15, pr and 24 bytes of locals
    constexpr uint32_t kLocalCell = 8;
    constexpr uint8_t kWorldKindSkipped = 30, kWorldModeSkipped = 7;
    constexpr float kFarAway = 0x1.333332p+2f;  // 4.8 (0x40999999)
    constexpr float kCellBonus = 0.95f;
    constexpr float kFramesToDistance = 0.01f;

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t playerA = ctx.player(a);
    const uint32_t playerB = ctx.player(b);
    const uint32_t ownerA = load<uint32_t>(playerA + kPlayerOwner);
    const uint32_t ownerB = load<uint32_t>(playerB + kPlayerOwner);
    const auto own_points = [](uint32_t owner) { return load<uint8_t>(owner + kOwnerUseOwnPoints) == 1; };
    const auto same_side = [&] { return load<int8_t>(playerA + kPlayerTeam) == load<int8_t>(playerB + kPlayerTeam); };
    const auto named = [&](int32_t index) {
        return load<int32_t>(load<uint32_t>(context.address + kContextIndexRecord) + 16) == index;
    };

    if (playerA == playerB) return a;
    if (same_side()) {
        if (own_points(ownerA) && named(a)) return a;
        if (own_points(ownerB) && named(b)) return b;
    }

    const int32_t roleA = call_game<int32_t>(kRoleCheck, playerA);
    const int32_t roleB = call_game<int32_t>(kRoleCheck, playerB);
    if (roleA == 0 && roleB == 1) return a;
    if (roleA == 1 && roleB == 0) return b;

    if (own_points(ownerA) && own_points(ownerB)) {
        if (!(load<int32_t>(ownerA + kOwnerRank) >= load<int32_t>(ownerB + kOwnerRank))) return a;
        if (load<int32_t>(ownerA + kOwnerRank) > load<int32_t>(ownerB + kOwnerRank)) return b;
        return load<float>(ownerB + kOwnerTargetDistance) > load<float>(ownerA + kOwnerTargetDistance) ? a : b;
    }

    call_game<void>(kPickTargetPoint, playerA);
    call_game<void>(kPickTargetPoint, playerB);
    const uint32_t world = ctx.world();
    int32_t framesB = load<int32_t>(ownerB + kOwnerFrames);
    int32_t framesA = load<int32_t>(ownerA + kOwnerFrames);
    float distanceB = load<float>(ownerB + kOwnerTargetDistance592);
    float distanceA = load<float>(ownerA + kOwnerTargetDistance592);
    const uint32_t worldAction = load<uint32_t>(world + kWorldFocusRecord);
    const auto is_focus = [&](uint32_t player) {
        return load<int32_t>(ctx.world() + kWorldFocusSlot) == load<int8_t>(player + kPlayerSlot);
    };

    bool scaledA = false, scaledB = false;
    const auto field_player = [](uint32_t player) { return load<int8_t>(player + kPlayerTeamPosition) != 0; };
    const bool considered = load<uint8_t>(worldAction + 17) != kWorldKindSkipped &&
                            load<uint8_t>(worldAction + 16) != kWorldModeSkipped && !own_points(ownerA) &&
                            !own_points(ownerB) && field_player(ctx.player(load<int32_t>(world + kWorldFocusSlot))) &&
                            same_side() && field_player(playerA) && field_player(playerB);
    if (considered) {
        bool farAhead;
        if (!(framesA >= framesB) && distanceA > kFarAway && !is_focus(playerA)) {
            farAhead = true;
        } else {
            farAhead = framesA > framesB && distanceB > kFarAway && !is_focus(playerB);
        }
        if (farAhead && !own_points(ownerA) && !own_points(ownerB)) {
            const int8_t side = load<int8_t>(playerA + kPlayerTeam);
            const uint32_t sideArgument = static_cast<uint32_t>(static_cast<int32_t>(side));
            if (static_cast<int8_t>(call_game<int32_t>(kClassifyPoseFlags, sideArgument, frame[kLocalCell])) != 0) {
                const int8_t sideCell = static_cast<int8_t>(
                    call_game<int32_t>(kMapCellFlags, sideArgument, load<uint32_t>(frame[kLocalCell])));
                const auto cell_of = [&](uint32_t owner) {
                    return static_cast<int8_t>(
                        call_game<int32_t>(kMapCellFlags, sideArgument, load<uint32_t>(owner + kOwnerCell)));
                };
                if (cell_of(ownerA) == sideCell) {
                    framesA = static_cast<int32_t>(op_ftrc(static_cast<float>(framesA) * kCellBonus));
                    scaledA = true;
                }
                if (cell_of(ownerB) == sideCell) {
                    framesB = static_cast<int32_t>(op_ftrc(static_cast<float>(framesB) * kCellBonus));
                    scaledB = true;
                }
            }
        }
    }

    if (scaledA || scaledB) {
        if (!(framesA >= framesB)) {
            const int32_t gap = static_cast<int32_t>(static_cast<uint32_t>(framesB) - static_cast<uint32_t>(framesA));
            distanceA = distanceA - distanceB;
            return static_cast<float>(gap) * kFramesToDistance > distanceA ? a : b;
        }
        if (!(framesB >= framesA)) {
            const int32_t gap = static_cast<int32_t>(static_cast<uint32_t>(framesA) - static_cast<uint32_t>(framesB));
            distanceB = distanceB - distanceA;
            return static_cast<float>(gap) * kFramesToDistance > distanceB ? a : b;
        }
        return distanceB > distanceA ? a : b;
    }
    if (framesA == framesB) return distanceA > distanceB ? b : a;
    return framesA >= framesB ? b : a;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E41D4, player_pick_pair_best, game::player::player_pick_pair_best)
