// The point a player takes up relative to the ball owner, on the side of its partner.
#include <utility>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;     // player_ai_pick_target_point(player): fills the AI's +0x240
constexpr uint32_t kStepTowardU16 = 0x0C05AB7C;       // s16_step_toward_masked(current, target, limit)
constexpr uint32_t kProbeCell = 0x0C100360;           // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kOwnerDistanceValue = 0x0C0DC244;  // player_owner_distance_value(first, second) -> float
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;       // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kPolarPointExtended = 0x0C0E4F38;  // player_polar_point_extended(player, angle, &x, &z, x, z, r)
constexpr uint32_t kPartnerPoint = 0x0C0DBE40;        // player_partner_point(player, partner, &x, &z; flag)
constexpr uint32_t kClassifyPoint = 0x0C100564;       // player_classify_point(team, x, z) -> class bits
constexpr uint32_t kNearestExcluding = 0x0C0E1C2E;    // team_nearest_member_excluding(team, a, b, c, x, z; d, offset)

}  // namespace

// The point (*outX, *outZ) for `player` with its partner `partner` (fifth argument: a byte flag on the stack that
// selects the extended placement). While the match state's counter +0xB8 is at most 240 and its player +0x3C is set,
// the point is simply 2 ahead of that player (x by the team's side scale). Otherwise it lies around a base point -
// the ball owner's position, or its target point when the owner's mode for its aim is not 2 - at the owner distance
// value, in a direction that:
// * starts from the team's heading (+0x5C) turned by up to a quarter turn to the base point's side - less, and with a
//   tighter step, when the partner is closer than 6 and it and the owner face alike - and steps towards the direction
//   from the partner to the base point;
// * with the flag set and the owner not ahead of both players (AI +0xFC against +0xF8), aims from the base point at
//   the goal mouth (when it is in the probe cell) or at the team's slot point.
void player_partner_point(uint32_t player, uint32_t partner, uint32_t outX, uint32_t outZ, ContextPointer context) {
    const int8_t extended = stack_argument<int8_t>(0);

    // Player and AI records.
    constexpr uint32_t kPlayerSide = 0x0E;  // s8, index into MatchContext::team
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiFacing = 0xF0;             // s16
    constexpr uint32_t kAiAimHeading = 0xF4;         // s16
    constexpr uint32_t kAiRank = 0xF8, kAiReach = 0xFC;  // floats
    constexpr uint32_t kAiAimX = 0x20C, kAiAimZ = 0x210;
    constexpr uint32_t kAiTargetX = 0x240, kAiTargetZ = 0x244;
    // Team record.
    constexpr uint32_t kTeamSlotAbove = 0x3A, kTeamSlotBelow = 0x3B;    // s8, chosen by the sign of a z
    constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;  // s8, chosen by an x comparison
    constexpr uint32_t kTeamReach = 0x40;        // float per slot
    constexpr uint32_t kTeamSideScale = 0x4C;    // float: every x bound below is a multiple of it
    constexpr uint32_t kTeamHeading = 0x5C;      // s16
    // Match state.
    constexpr uint32_t kStateTaker = 0x3C, kStateOwner = 0x50, kStatePhaseTime = 0xB8;

    constexpr int32_t kNone = -2;
    constexpr int32_t kLatePhase = 240;
    constexpr int8_t kModeCover = 2, kModeLine = 3;
    constexpr uint8_t kSlotTurnsBack = 1;  // slot byte value that turns the other way
    constexpr int32_t kProbeHit = 4;
    constexpr float kNearPartner = 6.0f;
    constexpr int32_t kEighthTurn = 4095, kSixteenthTurn = 2047, kQuarterTurn = 8191;
    constexpr float kGoalZoneX = 0x1.3647aep+6f;  // 77.57 (0x429B23D7)
    const float kFarPostX = 0x1.807ae0p+5f;       // 48.06 (0x42403D70)
    constexpr float kGoalLineX = 41.5f;
    const float kSlotDepth = 0x1.a47ae0p+1f;      // 3.285 (0x40523D70)
    constexpr float kSlotX = 51.875f;
    constexpr uint32_t kFrameBytes = 68;  // r8-r13, fr13-fr15, pr and 28 bytes of locals

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t pointX = frame[4], pointZ = frame[8];
    const uint32_t team = ctx.team(load<int8_t>(partner + kPlayerSide));
    const uint32_t partnerAi = load<uint32_t>(partner + kPlayerAi);
    const uint32_t playerAi = load<uint32_t>(player + kPlayerAi);
    const uint32_t state = ctx.state();
    const uint32_t owner = ctx.player(load<int32_t>(state + kStateOwner));
    const uint32_t ownerAi = load<uint32_t>(owner + kPlayerAi);

    if (load<int32_t>(state + kStatePhaseTime) <= kLatePhase && load<int32_t>(state + kStateTaker) != kNone) {
        const uint32_t taker = ctx.player(load<int32_t>(ctx.state() + kStateTaker));
        store<float>(outX, 2.0f * load<float>(team + kTeamSideScale) + load<float>(taker + kPlayerX));
        store<uint32_t>(outZ, load<uint32_t>(taker + kPlayerZ));
        return;
    }

    const auto mode = [&](bool beyond) { return load<int8_t>(team + (beyond ? kTeamModeBeyond : kTeamModeWithin)); };
    float baseX, baseZ;
    if (mode(load<float>(ownerAi + kAiAimX) > load<float>(owner + kPlayerX)) == kModeCover) {
        baseX = load<float>(owner + kPlayerX);
        baseZ = load<float>(owner + kPlayerZ);
    } else {
        call_game<void>(kPickTargetPoint, owner);
        baseX = load<float>(ownerAi + kAiTargetX);
        baseZ = load<float>(ownerAi + kAiTargetZ);
    }
    const int8_t slot = load<int8_t>(team + (baseZ > 0.0f ? kTeamSlotAbove : kTeamSlotBelow));

    // The context's direction routine (dx, dz) -> 16-bit angle.
    const auto direction = [&](float dx, float dz) {
        return call_game<int32_t>(load<uint32_t>(context.address), dx, dz);
    };
    // How far, as an unsigned 16-bit angle, the direction of (dx, dz) lies from the team's heading. The original asks
    // twice: once for the sign of the difference, once for its size.
    const auto turn_from_team = [&](const auto& delta) {
        const auto difference = [&]() {
            const auto [dx, dz] = delta();
            const uint16_t angle = static_cast<uint16_t>(direction(dx, dz));
            return static_cast<int16_t>(angle - load<int16_t>(team + kTeamHeading));
        };
        const int16_t sign = difference();
        const int16_t size = difference();
        return static_cast<uint16_t>(sign >= 0 ? size : -size);
    };

    bool aroundOwner = true;
    if (extended != 0) {
        aroundOwner = load<float>(ownerAi + kAiReach) > load<float>(partnerAi + kAiRank) &&
                      load<float>(ownerAi + kAiReach) > load<float>(playerAi + kAiRank);
    }
    uint32_t heading;
    if (aroundOwner) {
        const uint8_t side = static_cast<uint8_t>(slot);
        const float partnerDistance = planar_distance(load<float>(partner + kPlayerX) - load<float>(owner + kPlayerX),
                                                      load<float>(partner + kPlayerZ) - load<float>(owner + kPlayerZ));
        int32_t offset, limit;
        if (kNearPartner > partnerDistance) {
            const int16_t facingGap = static_cast<int16_t>(load<int16_t>(ownerAi + kAiAimHeading) -
                                                           load<int16_t>(partnerAi + kAiFacing));
            const uint16_t gap = static_cast<uint16_t>(facingGap >= 0 ? facingGap : -facingGap);
            if (gap < kEighthTurn) {
                offset = side == kSlotTurnsBack ? -kEighthTurn : kEighthTurn;
                limit = kEighthTurn;
            } else {
                const uint16_t ownerTurn = turn_from_team([&]() {
                    return std::pair<float, float>(load<float>(ownerAi + kAiAimX) - load<float>(owner + kPlayerX),
                                                   load<float>(ownerAi + kAiAimZ) - load<float>(owner + kPlayerZ));
                });
                const uint16_t partnerTurn = turn_from_team([&]() {
                    return std::pair<float, float>(load<float>(partner + kPlayerX) - load<float>(owner + kPlayerX),
                                                   load<float>(partner + kPlayerZ) - load<float>(owner + kPlayerZ));
                });
                if (ownerTurn < kEighthTurn && partnerTurn > kEighthTurn) {
                    offset = side == kSlotTurnsBack ? -kSixteenthTurn : kSixteenthTurn;
                    limit = 0;
                } else {
                    offset = side == kSlotTurnsBack ? -kQuarterTurn : kQuarterTurn;
                    limit = kEighthTurn;
                }
            }
        } else {
            offset = side == kSlotTurnsBack ? -kQuarterTurn : kQuarterTurn;
            limit = kSixteenthTurn;
        }
        const uint32_t start = static_cast<uint16_t>(offset + load<int16_t>(team + kTeamHeading));
        const uint32_t towardPartner = static_cast<uint16_t>(static_cast<int16_t>(
            direction(baseX - load<float>(partner + kPlayerX), baseZ - load<float>(partner + kPlayerZ))));
        heading = call_game<uint32_t>(kStepTowardU16, start, towardPartner, limit);
    } else if (call_game<int32_t>(kProbeCell, team, 3, baseX, baseZ) == kProbeHit) {
        const float dz = 0.0f - baseZ;
        const float bound = load<float>(team + kTeamSideScale) * kGoalZoneX / 2.0f;
        const float aimX = mode(load<float>(owner + kPlayerX) > bound) == kModeLine ? kFarPostX : kGoalLineX;
        const float dx = load<float>(team + kTeamSideScale) * aimX - baseX;
        heading = static_cast<uint16_t>(static_cast<int16_t>(direction(dx, dz)));
    } else {
        const uint32_t slotReach = team + kTeamReach + 4 * static_cast<uint32_t>(static_cast<uint8_t>(slot));
        const float dz = load<float>(slotReach) * kSlotDepth - baseZ;
        const float dx = load<float>(team + kTeamSideScale) * kSlotX - baseX;
        heading = static_cast<uint16_t>(static_cast<int16_t>(direction(dx, dz)));
    }

    const float radius = call_game<float>(kOwnerDistanceValue, player, partner);
    if (extended == 0) {
        call_game<void>(kPolarOffset16, heading, pointX, pointZ, baseX, baseZ, radius);
    } else {
        call_game<void>(kPolarPointExtended, player, heading, pointX, pointZ, baseX, baseZ, radius);
    }
    store<uint32_t>(outX, load<uint32_t>(pointX));
    store<uint32_t>(outZ, load<uint32_t>(pointZ));
}

// The team-mate who takes up `player`'s own partner point (player_partner_point with the player as its own partner):
// the member of the player's side nearest to it, never the player itself and, unless they are allowed in, not the
// role players 1, 3 and 2 (formation codes +0x17F/+0x181/+0x180, or the fixed +0x9E/+0xA0/+0x9F).
//
// Every role player stays out when the opposing record is blocked (+0x328), the match state's +0xD8 is 1 or the
// point's class has bit 0x20 or 0x40 - and also, with the team chasing (+0x368) and the point beyond its far line
// (+0x370 plus twice +0x48), when the class lacks bit 0x80. Role 2 is out when the team's line mode (+0x80) is 4 or
// in formation shape +0x14F 4, and any role player is out when its AI's +0xEC is 1. In the remaining cases a role
// player only stays in when it is at least 6 from the point and not nearer to it than the player: role 2 when the
// line mode is not 4, roles 1 and 3 when it is. (For role 2 the player's own distance takes the point's x for both
// axes.)
int32_t player_choose_partner(uint32_t player, ContextPointer context) {
    // Player and AI records.
    constexpr uint32_t kPlayerNumber = 0x0C, kPlayerSide = 0x0E;  // s8
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiUnavailable = 0xEC;   // u8: 1 keeps the role player out
    // Team record.
    constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;  // s8, chosen by an x comparison
    constexpr uint32_t kTeamMargin = 0x48;      // float
    constexpr uint32_t kTeamUseFixedRoles = 0x7C;  // s8: 0 maps roles through the formation codes
    constexpr uint32_t kTeamLineMode = 0x80;    // s8
    constexpr uint32_t kTeamFixedRoles = 0x9D;  // s8 per role: player number
    constexpr uint32_t kTeamShapeD = 0x14F;     // s8
    constexpr uint32_t kTeamRoleCodes = 0x17E;  // s8 per role: slot code
    constexpr uint32_t kTeamCodeSlots = 0x183 - 47;  // + slot code: player number (slot codes are slot + 47)
    constexpr uint32_t kTeamBlocked = 0x328;    // word: 1 keeps every role player out
    constexpr uint32_t kTeamChaser = 0x368;     // word: player number, -2 for none
    constexpr uint32_t kTeamLineFar = 0x370;    // float
    // Match state.
    constexpr uint32_t kStateForce = 0xD8;

    constexpr int32_t kNone = -2;
    constexpr int8_t kModeLine = 3, kLineModeInner = 4;
    constexpr int32_t kClassKeepOut = 0x60, kClassAllowRoles = 0x80;
    constexpr float kMinimumGap = 6.0f;
    constexpr uint32_t kFrameBytes = 40;  // r11-r13, fr12, pr and 20 bytes of locals
    constexpr uint32_t kPointX = 0, kPointZ = 4;

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    {
        const PushedWords flag{0};
        call_game<void>(kPartnerPoint, player, player, frame[kPointX], frame[kPointZ]);
    }
    const float pointX = load<float>(frame[kPointX]);
    const float pointZ = load<float>(frame[kPointZ]);
    const int32_t pointClass = call_game<int32_t>(kClassifyPoint, team, pointX, pointZ);

    const auto search = [&](int32_t first, int32_t second, int32_t third) {
        const PushedWords pushed{1, static_cast<uint32_t>(third)};
        return call_game<int32_t>(kNearestExcluding, static_cast<int32_t>(load<int8_t>(player + kPlayerSide)),
                                  static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)), first, second, pointX,
                                  pointZ);
    };
    if (load<int32_t>(team + kTeamBlocked) == 1 || load<int32_t>(ctx.state() + kStateForce) == 1 ||
        (pointClass & kClassKeepOut) != 0) {
        return search(kNone, kNone, kNone);
    }

    // Role players 1, 3 and 2.
    const float farLine = load<float>(team + kTeamLineFar);
    const float margin = load<float>(team + kTeamMargin) * 2.0f;
    int32_t role[3];
    if (load<int8_t>(team + kTeamUseFixedRoles) == 0) {
        const auto coded = [&](uint32_t roleIndex) {
            const int8_t code = load<int8_t>(team + kTeamRoleCodes + roleIndex);
            return static_cast<int32_t>(
                load<int8_t>(team + kTeamCodeSlots + static_cast<uint32_t>(static_cast<int32_t>(code))));
        };
        role[0] = coded(1);
        role[1] = coded(3);
        role[2] = load<int8_t>(team + kTeamShapeD) == kLineModeInner ? kNone : coded(2);
    } else {
        role[0] = load<int8_t>(team + kTeamFixedRoles + 1);
        role[1] = load<int8_t>(team + kTeamFixedRoles + 3);
        role[2] = load<int8_t>(team + kTeamLineMode) == kLineModeInner ? kNone
                                                                      : load<int8_t>(team + kTeamFixedRoles + 2);
    }
    const auto unavailable = [&](int32_t number) {
        return load<uint8_t>(load<uint32_t>(ctx.player(number) + kPlayerAi) + kAiUnavailable) == 1;
    };
    if (unavailable(role[0])) role[0] = kNone;
    if (unavailable(role[1])) role[1] = kNone;
    if (load<int8_t>(team + kTeamLineMode) != kLineModeInner && unavailable(role[2])) role[2] = kNone;

    if (load<int32_t>(team + kTeamChaser) != kNone) {
        const bool beyond = pointX > farLine + margin;
        if (load<int8_t>(team + (beyond ? kTeamModeBeyond : kTeamModeWithin)) != kModeLine) {
            return search(role[0], role[1], role[2]);
        }
    }
    if ((pointClass & kClassAllowRoles) == 0) return search(kNone, kNone, kNone);

    const auto distance_from_point = [&](int32_t number) {
        const uint32_t who = ctx.player(number);
        return planar_distance(load<float>(who + kPlayerX) - pointX, load<float>(who + kPlayerZ) - pointZ);
    };
    // A role player stays in when it is not nearer than the player and at least kMinimumGap from the point.
    const auto keep = [&](float playerDistance, int32_t number) {
        const float distance = distance_from_point(number);
        return !(playerDistance > distance) && !(kMinimumGap > distance);
    };
    if (load<int8_t>(team + kTeamLineMode) != kLineModeInner) {
        if (role[2] == kNone) return search(role[0], role[1], role[2]);
        const float playerDistance = planar_distance(load<float>(player + kPlayerX) - pointX,
                                                     load<float>(player + kPlayerZ) - pointX);
        if (!keep(playerDistance, role[2])) role[2] = kNone;
    } else {
        const float playerDistance = planar_distance(load<float>(player + kPlayerX) - pointX,
                                                     load<float>(player + kPlayerZ) - pointZ);
        if (role[0] != kNone && !keep(playerDistance, role[0])) role[0] = kNone;
        if (role[1] != kNone && !keep(playerDistance, role[1])) role[1] = kNone;
    }
    return search(role[0], role[1], role[2]);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DBE40, player_partner_point, game::player::player_partner_point)
VS2_GAME_FUNCTION(0x0C10415C, player_choose_partner, game::player::player_choose_partner)
