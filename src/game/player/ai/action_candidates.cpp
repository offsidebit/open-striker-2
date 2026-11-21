// The goal-side aim of a player's action candidate: one of four points across the goal line ahead of the team
// (41.5 to 49.75 along its direction, z = 0) chosen by how well the player's facing and its AI aim angle point at
// them, then the map cell pair of the resulting angle.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kAngleNearClass = 0x0C1024AC;  // player_angle_near_class(team, angle, 4) -> 3 near a quarter turn
constexpr uint32_t kCellLookupPair = 0x0C0E1684;  // map_cell_lookup_pair(angle, parameter, &angle)

constexpr uint32_t kEntryBytes = 44;      // the candidate list holds one 44-byte entry per side
constexpr uint32_t kEntryAimX = 12, kEntryAimZ = 16;  // floats

constexpr uint32_t kPlayerTeam = 14;      // s8
constexpr uint32_t kPlayerFlags = 24;     // word: bit 1 mirrors the animation's turn
constexpr uint32_t kPlayerAnim = 68;      // s16: animation id
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiFacing = 52;        // word: 16-bit angle
constexpr uint32_t kAiAim = 680;          // word: 16-bit angle
constexpr uint32_t kCtxAnimRecords = 56;  // pointer: animation record per animation id
constexpr uint32_t kAnimTurn = 84;        // word: the animation's turn
constexpr uint32_t kTeamDirection = 72;   // float: +1 or -1
constexpr uint32_t kWorldReference = 14488;  // pointer: record with x +8
constexpr uint32_t kParameterFlag = 1;    // byte of the parameter record, cleared at the end

constexpr int32_t kPoints = 4;
constexpr float kFirstPoint = 41.5f, kPointStep = 2.75f;
constexpr float kPointX[kPoints] = {49.75f, 47.0f, 44.25f, 41.5f};  // the points from the farthest
const float kWideZ = 0x1.419998p+4f;      // 20.1 (0x41A0CCCC)
const float kDegree = 0x1.6c16c0p+7f;     // 182.044434 (0x43360B60): binary angle units per degree
constexpr uint32_t kTightTurn = 4095, kQuarterTurn = 12287;
constexpr uint32_t kTightGap = 2002, kWideGap = 10922, kOpenGap = 18204;
constexpr uint32_t kStraightAim = 4187, kSmallTurn = 1456, kMiddleTurn = 12196;

// Magnitude of the 16-bit angle difference a - b.
uint32_t angle_gap(uint32_t a, uint32_t b) {
    const int16_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

}  // namespace

// For the entry of the player's side in `out` (z +16 set to 0), the aim x (+12) is one of the points at 49.75, 47,
// 44.25 and 41.5 along the team's direction. Each point has a turn from the player's facing (AI +52) and one from
// its AI aim (+680). The candidates start as the points 1..3 with point 0 as the default; the aim's turn from the
// world reference gives the gap a candidate's aim turn must stay under (2002 below 4095, 10922 below 12287, else
// 18204). For an aim in the near class (player_angle_near_class 3) the open case takes point 3 outright; otherwise
// the open case out wide (|z| > 20.1) keeps only point 1, and a player inside 41.5 of the centre considers points
// 2..3 with point 1 as the default. The candidate with the smallest facing turn among those within the gap wins,
// else the smallest among all. When the player looks almost straight down the pitch (within 4187 of its aim), the
// angle to the chosen point is snapped to 0, 45 or 90 degrees off the aim; map_cell_lookup_pair then gets the angle
// relative to the aim plus the animation's turn (+84, negated when mirrored), with `parameter`, whose byte +1 is
// cleared.
void ai_build_action_candidates(uint32_t out, uint32_t player, uint32_t parameter, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 96;   // r8-r13, fr12-fr15, pr, MACL and 48 bytes of locals
    constexpr uint32_t kLocalAngle = 4;    // the aim angle, rewritten by map_cell_lookup_pair
    const SavedCalleeSavedFloats savedFloats;
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const auto angleTo = [&](float dx, float dz) {
        const int32_t angle = context_angle(context.address, dx, dz);
        return static_cast<uint16_t>(static_cast<int16_t>(angle));
    };

    const int8_t teamIndex = load<int8_t>(player + kPlayerTeam);
    const uint32_t team = ctx.team(teamIndex);
    const uint32_t entry = out + multiply_32(kEntryBytes, static_cast<uint32_t>(static_cast<int32_t>(teamIndex)));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t anim = load<uint32_t>(load<uint32_t>(context.address + kCtxAnimRecords) +
                                         4 * load<int16_t>(player + kPlayerAnim));
    const bool mirrored = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0;
    const uint32_t animTurn = mirrored ? 0u - load<uint32_t>(anim + kAnimTurn) : load<uint32_t>(anim + kAnimTurn);
    const uint32_t aim = load<uint32_t>(ai + kAiAim);
    const uint32_t facing = load<uint32_t>(ai + kAiFacing);
    store<float>(entry + kEntryAimZ, 0.0f);

    // Per point, from the farthest: the turn from the aim and from the facing.
    uint16_t aimTurn[kPoints], facingTurn[kPoints];
    for (int32_t i = 0; i < kPoints; ++i) {
        const float pointX = load<float>(team + kTeamDirection) * (kPointStep * static_cast<float>(i) + kFirstPoint);
        const float dz = load<float>(entry + kEntryAimZ) - load<float>(player + kPlayerZ);
        const uint32_t towards = angleTo(pointX - load<float>(player + kPlayerX), dz);
        facingTurn[kPoints - 1 - i] = static_cast<uint16_t>(angle_gap(towards, facing));
        aimTurn[kPoints - 1 - i] = static_cast<uint16_t>(angle_gap(towards, aim));
    }

    const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
    const uint32_t towardsReference =
        angleTo(load<float>(reference + 8) - load<float>(player + kPlayerX), -load<float>(player + kPlayerZ) + 0.0f);
    const uint32_t referenceGap = angle_gap(aim, towardsReference);
    int32_t first = 1, last = 4, best = 0;
    uint32_t gap;
    if (call_game<int32_t>(kAngleNearClass, team, aim, 4) == 3) {
        if (referenceGap < kTightTurn) {
            gap = kTightGap;
        } else if (referenceGap < kQuarterTurn) {
            gap = kWideGap;
        } else {
            gap = kOpenGap;
            first = 4;
            best = 3;
        }
    } else {
        if (referenceGap < kTightTurn) {
            gap = kTightGap;
        } else if (referenceGap < kQuarterTurn) {
            gap = kWideGap;
        } else {
            if (std::fabs(load<float>(player + kPlayerZ)) > kWideZ) last = 2;
            gap = kOpenGap;
        }
        if (kFirstPoint > std::fabs(load<float>(player + kPlayerX))) {
            first = 2;
            last = 4;
            best = 1;
        }
    }

    bool found = false;
    for (int32_t k = first; k < last; ++k) {
        if (aimTurn[k] >= gap) continue;
        found = true;
        if (facingTurn[k] < facingTurn[best]) best = k;
    }
    if (!found) {
        for (int32_t k = first; k < last; ++k) {
            if (facingTurn[k] < facingTurn[best]) best = k;
        }
    }
    store<float>(entry + kEntryAimX, load<float>(team + kTeamDirection) * kPointX[best]);

    // The player's own direction straight down the pitch: (x - x, 0 - z), evaluated twice as in the original.
    const auto ownTurn = [&] {
        const float x = load<float>(player + kPlayerX);
        return static_cast<int16_t>(angleTo(x - x, -load<float>(player + kPlayerZ) + 0.0f) - aim);
    };
    int32_t ownGap;
    if (ownTurn() >= 0) ownGap = ownTurn();
    else ownGap = -ownTurn();
    uint32_t angle;
    const auto towardsAim = [&] {
        const float dz = load<float>(entry + kEntryAimZ) - load<float>(player + kPlayerZ);
        return angleTo(load<float>(entry + kEntryAimX) - load<float>(player + kPlayerX), dz);
    };
    if (static_cast<uint16_t>(ownGap) < kStraightAim) {
        const int16_t turn = static_cast<int16_t>(towardsAim() - aim);
        const uint32_t size = angle_gap(static_cast<uint32_t>(turn), 0);
        int32_t degrees = size <= kSmallTurn ? 0 : size <= kMiddleTurn ? 45 : 90;
        if (turn < 0) degrees = -degrees;
        angle = op_ftrc(static_cast<float>(degrees) * kDegree) + aim;
    } else {
        angle = towardsAim();
    }
    store<uint32_t>(frame[kLocalAngle], angle);
    const int16_t offAim = static_cast<int16_t>(load<uint32_t>(frame[kLocalAngle]) - aim);
    const int16_t lookup = static_cast<int16_t>(offAim + animTurn);
    call_game(kCellLookupPair, static_cast<int32_t>(lookup), parameter, frame[kLocalAngle]);
    store<uint8_t>(parameter + kParameterFlag, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AE0EA, ai_build_action_candidates, game::player::ai_build_action_candidates)
