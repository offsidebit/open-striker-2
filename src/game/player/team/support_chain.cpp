// The support chain of a player pair: which of the two leads, and up to three team-mates that follow it, read off the
// team's formation rows.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kStepMotion = 0x0C0C97B6;      // player_step_motion(ai, &x, &z)
constexpr uint32_t kTargetIsFree = 0x0C104AEE;    // player_distance_to_target(unused, player) -> 1 when free
constexpr uint32_t kLerpFrac16 = 0x0C10A02A;      // math_lerp_frac16(fraction, from, to)

}  // namespace

// Builds the support chain of the pair record `pair` (player numbers at +0 and +4) of team `teamIndex`, unless that
// team is the controlled one or the chain is switched off.
//
// The leader is the member whose role (AI +0x11) has the higher class in the table at 0C17ADA6; on a tie the member
// whose stepped position lies nearer the team's point (+0x2E8) wins. The first member, in that order, whose step
// target is free (player_distance_to_target) becomes the chain's head. From there each link follows the head's
// formation row (+0x190, three slot codes per position): a code below 58 names a slot directly, a larger code names
// one of the two slots in a row of the team's pair block (+0x1BC) and picks by a cost - the distance to the head's
// stepped position plus a turn penalty (codes 58..61), or the z distance alone (62 and up); codes 58/59 and 62/63
// (block rows 0/1) prefer the lower cost, 60/61 and 64/65 the higher. Each link stores the chosen number at +8 and
// the one it follows at +0x14 (word arrays), and the chain ends at code -2, after three links or at a player whose
// step target is not free.
void team_build_support_chain(uint32_t pair, uint32_t teamIndex, ContextPointer context) {
    // Pair record.
    constexpr uint32_t kPairFirst = 0x00, kPairSecond = 0x04;  // words: player numbers, -2 for none
    constexpr uint32_t kPairLinks = 0x08, kPairLinkFrom = 0x14;  // word arrays, one entry per link
    // Player and AI records.
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kPlayerPosition = 0x0D;  // s8: formation position
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kAiRole = 0x11;          // s8, index into kRoleClasses
    constexpr uint32_t kAiHeading = 0x7C;       // s16
    // Team record.
    constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;  // s8, chosen by the ball's x
    constexpr uint32_t kTeamSideScale = 0x4C;   // float
    constexpr uint32_t kTeamRows = 0x190;       // 11 pointers, one per position, to 3 slot codes
    constexpr uint32_t kTeamCodeSlots = 0x183 - 47;  // + slot code: player number (slot codes are slot + 47)
    constexpr uint32_t kTeamPairBlock = 0x1BC;  // 2 rows of 2 slot codes
    constexpr uint32_t kTeamPointX = 0x2E8, kTeamPointZ = 0x2EC;
    constexpr uint32_t kTeamPivot = 0x308;      // word: player number; position 0 switches the chain off
    constexpr uint32_t kTeamBlocked = 0x328;    // word: 1 switches the chain off
    // Match state and world.
    constexpr uint32_t kStateControlledTeam = 0x34;
    constexpr uint32_t kWorldBallX = 0x3964;

    constexpr uint32_t kRoleClasses = 0x0C17ADA6;  // s8 per role
    constexpr float kBallZoneX = 33.37f;            // 0x42057AE1
    constexpr int8_t kModeLine = 3;
    constexpr uint8_t kStrongClass = 2;
    constexpr int32_t kNone = -2;
    constexpr int8_t kCodeEnd = -2;
    constexpr int32_t kFirstBlockCode = 58, kFirstHighCode = 60;  // per row of the block: low cost, then high cost
    constexpr int32_t kFirstZCode = 62, kFirstHighZCode = 64;
    constexpr uint32_t kRowLength = 3;
    constexpr uint32_t kFrameBytes = 116;  // r8-r13, fr13-fr15, pr and 76 bytes of locals

    // The routines below see two constants the original keeps in callee-saved float registers (the step correction
    // reads them as its starting line point); they are put back on return.
    const SavedCalleeSavedFloats savedFloats;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = ctx.team(static_cast<uint8_t>(teamIndex));
    const uint32_t firstAi = load<uint32_t>(ctx.player(load<int32_t>(pair + kPairFirst)) + kPlayerAi);
    const uint32_t secondAi = load<uint32_t>(ctx.player(load<int32_t>(pair + kPairSecond)) + kPlayerAi);

    if (load<uint32_t>(ctx.state() + kStateControlledTeam) == static_cast<uint8_t>(teamIndex)) return;
    if (load<int8_t>(ctx.player(load<int32_t>(team + kTeamPivot)) + kPlayerPosition) == 0) return;
    if (load<int32_t>(pair + kPairFirst) == kNone) return;
    if (load<int32_t>(pair + kPairSecond) == kNone) return;
    if (load<int32_t>(team + kTeamBlocked) == 1) return;

    uint8_t firstClass = static_cast<uint8_t>(load<int8_t>(kRoleClasses + load<int8_t>(firstAi + kAiRole)));
    uint8_t secondClass = static_cast<uint8_t>(load<int8_t>(kRoleClasses + load<int8_t>(secondAi + kAiRole)));
    if (firstClass == 0 && secondClass == 0) return;
    const float ballBound = load<float>(team + kTeamSideScale) * kBallZoneX;
    const bool ballBeyond = load<float>(ctx.world() + kWorldBallX) > ballBound;
    if (load<int8_t>(team + (ballBeyond ? kTeamModeBeyond : kTeamModeWithin)) == kModeLine &&
        firstClass < kStrongClass && secondClass < kStrongClass) {
        return;  // with the ball in the line zone only a strong role leads
    }

    g_cpu.fr.f[14] = kTinySquare;
    if (firstClass == secondClass) {
        // Tie: the member stepping nearer to the team's point gets the extra class.
        const uint32_t stepX = frame[32], stepZ = frame[36];
        call_game<void>(kStepMotion, firstAi, stepX, stepZ);
        const float firstDistance = planar_distance(load<float>(team + kTeamPointX) - load<float>(stepX),
                                                    load<float>(team + kTeamPointZ) - load<float>(stepZ));
        call_game<void>(kStepMotion, secondAi, stepX, stepZ);
        const float secondDistance = planar_distance(load<float>(team + kTeamPointX) - load<float>(stepX),
                                                     load<float>(team + kTeamPointZ) - load<float>(stepZ));
        if (secondDistance > firstDistance) ++firstClass;
        else ++secondClass;
    }
    uint8_t order[2];
    if (firstClass > secondClass) {
        order[0] = static_cast<uint8_t>(load<uint32_t>(pair + kPairFirst));
        order[1] = load<uint8_t>(pair + kPairSecond);
    } else {
        order[1] = static_cast<uint8_t>(load<uint32_t>(pair + kPairFirst));
        order[0] = static_cast<uint8_t>(load<uint32_t>(pair + kPairSecond));
    }
    int32_t head = kNone;
    for (const uint8_t number : order) {
        if (call_game<int32_t>(kTargetIsFree, pair, ctx.player(number)) == 1) {
            head = number;
            break;
        }
    }
    if (head == kNone) return;

    const uint32_t row = load<uint32_t>(team + kTeamRows + 4 * static_cast<uint32_t>(
                                                              load<int8_t>(ctx.player(head) + kPlayerPosition)));
    const uint32_t rowEnd = row + kRowLength;
    g_cpu.fr.f[13] = 2.0f;
    if (row >= rowEnd) return;

    // The head's stepped position, which the block codes measure from.
    const uint32_t headX = frame[4], headZ = frame[0];
    const auto block_slot = [&](uint32_t blockRow, uint32_t which) {
        const int8_t code = load<int8_t>(team + kTeamPairBlock + blockRow + which);
        return static_cast<int32_t>(load<int8_t>(team + kTeamCodeSlots + static_cast<uint32_t>(code)));
    };
    // Distance from the head's stepped position to the team-mate plus a penalty for how far the mate must turn
    // (its heading against the direction from it to that position): 0 when facing it, 2 at a half turn.
    const auto turn_cost = [&](int32_t number) {
        const uint32_t mate = ctx.player(number);
        const uint32_t mateAi = load<uint32_t>(mate + kPlayerAi);
        const auto turn = [&]() {
            const int32_t heading = load<int16_t>(mateAi + kAiHeading);
            const PushedWords savedHeading{static_cast<uint32_t>(heading)};
            const float dz = load<float>(headZ) - load<float>(mate + kPlayerZ);
            const float dx = load<float>(headX) - load<float>(mate + kPlayerX);
            const int32_t direction = call_game<int32_t>(load<uint32_t>(context.address), dx, dz);
            return static_cast<int16_t>(heading - static_cast<uint16_t>(direction));
        };
        const int16_t turnSign = turn();
        const int16_t turnAngle = turn();
        const uint16_t fraction = static_cast<uint16_t>(turnSign >= 0 ? turnAngle : -turnAngle);
        const float penalty = call_game<float>(kLerpFrac16, static_cast<uint32_t>(fraction), 0.0f, 2.0f);
        const float distance = planar_distance(load<float>(mate + kPlayerX) - load<float>(headX),
                                               load<float>(mate + kPlayerZ) - load<float>(headZ));
        return distance + penalty;
    };
    const auto z_cost = [&](int32_t number) {
        const float mateZ = load<float>(ctx.player(number) + kPlayerZ);
        const float stepZ = load<float>(headZ);
        const float dz = mateZ - stepZ;
        return 0.0f > dz ? -mateZ + stepZ : dz;
    };

    uint32_t cursor = row;
    uint32_t link = 0;
    do {
        const int8_t code = load<int8_t>(cursor++);
        if (code == kCodeEnd) return;
        int32_t next;
        if (code < kFirstBlockCode) {
            next = load<int8_t>(team + kTeamCodeSlots + static_cast<uint32_t>(static_cast<int32_t>(code)));
        } else {
            call_game<void>(kStepMotion, load<uint32_t>(ctx.player(head) + kPlayerAi), headX, headZ);
            const bool byTurn = code < kFirstZCode;
            const bool preferHigh = byTurn ? code >= kFirstHighCode : code >= kFirstHighZCode;
            const int32_t first = byTurn ? kFirstBlockCode : kFirstZCode;
            const uint32_t blockRow = 2 * static_cast<uint32_t>(code - (preferHigh ? first + 2 : first));
            const int32_t mateA = block_slot(blockRow, 0);
            float costA, costB;
            int32_t mateB;
            if (byTurn) {
                costA = turn_cost(mateA);
                mateB = block_slot(blockRow, 1);
                costB = turn_cost(mateB);
            } else {
                mateB = block_slot(blockRow, 1);
                costA = z_cost(mateA);
                costB = z_cost(mateB);
            }
            next = (preferHigh ? costA > costB : costB > costA) ? mateA : mateB;
        }
        store<uint32_t>(pair + kPairLinks + link, static_cast<uint32_t>(next));
        store<uint32_t>(pair + kPairLinkFrom + link, static_cast<uint32_t>(head));
        if (call_game<int32_t>(kTargetIsFree, pair, ctx.player(next)) != 1) return;
        head = next;
        link += 4;
    } while (cursor < rowEnd);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C104508, team_build_support_chain, game::player::team_build_support_chain)
