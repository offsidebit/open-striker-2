// Marking of the two most dangerous opponents: which attackers a team watches and which of its role players (the
// formation's roles 0..4 across the pitch) marks each of them.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kProbeCell = 0x0C100360;         // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kKindFlagTest = 0x0C10A056;      // player_kind_flag_test(kind, flags)
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;   // player_check_match_owner() -> non-zero in owner states
constexpr uint32_t kFreeLane = 0x0C0E33BE;          // ai_point_is_free_lane(player, slot) -> 1 when free
constexpr uint32_t kRoleAxisMeans = 0x0C101C9E;     // team_role_axis_means(team, &a, &b, &c)
constexpr uint32_t kNearestExcl2 = 0x0C0E1BA8;      // team_find_nearest_excl2(team, first, second, offset, x, z)
constexpr uint32_t kNearestExcluding = 0x0C0E1C2E;  // team_nearest_member_excluding(team, first, second, third,
                                                    //   x, z; pushed: fourth, offset)
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;     // math_polar_offset16(angle, &a, &b, baseA, baseB, radius)

}  // namespace

// Picks the two opponents the team watches - the first nearest to the team's point (+0x2E8) at a z depending on the
// ball's side, the second a free-standing member of the other team's slot list (+0x338..) or the nearest after the
// first - and stores them at +0x28C/+0x290. Each is given a role band from the side of the role axis means
// (team_role_axis_means) its z lies on: 0 or 4 on the wings, 1 or 3 inside. Then the first attacker's band may change
// to the central role 2 (or, in line mode 4, to the inner role) when that player is nearer to the point 4 ahead of the
// attacker along its heading, and the numbers of the role players for both bands are stored at +0x284/+0x288.
void team_assign_attacker_marks(uint32_t team, ContextPointer context) {
    // Team record.
    constexpr uint32_t kTeamOtherIndex = 0x01;   // s8: index of the opposing team in MatchContext::team
    constexpr uint32_t kTeamSlotAbove = 0x3A, kTeamSlotBelow = 0x3B;  // s8, chosen by the sign of a z
    constexpr uint32_t kTeamReach = 0x40;        // float per slot
    constexpr uint32_t kTeamUseFixedRoles = 0x7C;  // s8: 0 maps roles through the formation codes
    constexpr uint32_t kTeamLineMode = 0x80;     // s8: 4 selects the inner-role variant
    constexpr uint32_t kTeamFixedRoles = 0x9D;   // s8 per role: player number
    constexpr uint32_t kTeamCodeSlots = 0x183 - 47;  // + slot code: player number (slot codes are slot + 47)
    constexpr uint32_t kTeamRoleCodes = 0x17E;   // s8 per role: slot code
    constexpr uint32_t kTeamLinkedNumber = 0x278;  // word: player number, -2 for none
    constexpr uint32_t kTeamLinkedSide = 0x280;  // word: non-zero picks the roles 1/0 over 3/4
    constexpr uint32_t kTeamMarkers = 0x284;     // two words: player numbers of the markers
    constexpr uint32_t kTeamFirstAttacker = 0x28C, kTeamSecondAttacker = 0x290;  // words: player numbers
    constexpr uint32_t kTeamPointX = 0x2E8;
    constexpr uint32_t kTeamHolder = 0x308;      // word: player number
    constexpr uint32_t kTeamSlotList = 0x338;    // three words: player numbers
    constexpr uint32_t kTeamCoverPlayer = 0x354;  // word: player number
    constexpr uint32_t kTeamFlagsB = 0x2DB;      // s8
    constexpr uint32_t kTeamKind = 0x2DD;        // s8, for player_kind_flag_test
    // Player and AI records.
    constexpr uint32_t kPlayerNumber = 0x0C;     // s8
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiKind = 0xB2;           // s8
    constexpr uint32_t kAiFlags = 0xB4;          // word: bit 1, bits 1 and 4
    constexpr uint32_t kAiHeading = 0xF4;        // word: 16-bit angle
    // Match context, state, world and ball.
    constexpr uint32_t kCtxBallRecord = 0x14;
    constexpr uint32_t kBallX = 0x58, kBallZ = 0x5C;
    constexpr uint32_t kBallHolder = 0x7E;       // s8: player number
    constexpr uint32_t kStateCode = 0x04, kStateControlledTeam = 0x34, kStateOwner = 0x50, kStateMode = 0xD8;
    constexpr uint32_t kWorldBallFlag = 0x3958;  // s8
    constexpr uint32_t kWorldBallX = 0x3964, kWorldBallZ = 0x3968;

    constexpr int32_t kNone = -2;
    constexpr uint32_t kProbeSlot = 3;
    constexpr int32_t kProbeHit = 4;
    constexpr uint32_t kSlotListLength = 3;
    constexpr uint32_t kFlagFree = 0x02, kFlagsMarkable = 0x12;
    constexpr int8_t kKindSpecial = 3, kLineModeInner = 4;
    constexpr int32_t kCentralRole = 2;
    const float kFarScale = 0x1.419998p+4f;     // 20.1 (0x41A0CCCC)
    const float kNearScale = 0x1.e47ae0p+1f;    // 3.785 (0x40723D70)
    const float kShallowScale = 0x1.a47ae0p+1f;  // 3.285 (0x40523D70)
    constexpr float kLeadDistance = 4.0f;
    constexpr uint32_t kFrameBytes = 116;  // r8-r13, fr12-fr15, pr and 72 bytes of locals

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t meanA = frame[8], meanB = frame[12], meanC = frame[16];  // role means (1, 3), (1, 0), (3, 4)
    const uint32_t leadX = frame[20], leadZ = frame[24];

    const int32_t otherIndex = load<int8_t>(team + kTeamOtherIndex);
    const uint32_t other = ctx.team(otherIndex);
    int32_t candidate = kNone;
    const uint32_t coverAi = load<uint32_t>(ctx.player(load<int32_t>(team + kTeamCoverPlayer)) + kPlayerAi);
    const int8_t coverKind = load<int8_t>(coverAi + kAiKind);
    const uint32_t stateCode = load<uint32_t>(ctx.state() + kStateCode);
    int32_t band[2] = {kNone, kNone};
    int32_t excludedA = kNone, excludedB = kNone;

    float ballX, ballZ;
    if (load<int8_t>(ctx.world() + kWorldBallFlag) == 0 && (stateCode == 6 || stateCode == 7)) {
        const uint32_t ball = load<uint32_t>(context.address + kCtxBallRecord);
        ballX = load<float>(ball + kBallX);
        ballZ = load<float>(ball + kBallZ);
    } else {
        ballX = load<float>(ctx.world() + kWorldBallX);
        ballZ = load<float>(ctx.world() + kWorldBallZ);
    }
    const int32_t ballCell = call_game<int32_t>(kProbeCell, team, kProbeSlot, ballX, ballZ);
    const int8_t ballSlot = load<int8_t>(team + (ballX > 0.0f ? kTeamSlotAbove : kTeamSlotBelow));
    const float reach = load<float>(team + kTeamReach + 4 * static_cast<uint32_t>(static_cast<int32_t>(ballSlot)));
    const float nearDepth = reach * kNearScale;
    const float farDepth = reach * kFarScale;
    // True when the ball's z, measured against `bound`, still falls on the ball's own slot side.
    const auto same_ball_side = [&](float bound) {
        return load<int8_t>(team + (ballZ > bound ? kTeamSlotAbove : kTeamSlotBelow)) == ballSlot;
    };
    const auto role_means = [&]() { call_game<void>(kRoleAxisMeans, team, meanA, meanB, meanC); };
    const auto owner = [&]() { return ctx.player(load<int32_t>(ctx.state() + kStateOwner)); };

    float firstZ = 0.0f, secondZ;
    if (load<int8_t>(team + kTeamListFlag) == 0) {
        if (load<int8_t>(team) != load<int32_t>(ctx.state() + kStateControlledTeam)) return;
        if (load<int8_t>(team + kTeamKind) == kKindSpecial) return;
        if (call_game<int32_t>(kKindFlagTest, static_cast<int32_t>(coverKind), 12) != 0) {
            if (call_game<int32_t>(kCheckMatchOwner) == 0) return;
            if (call_game<int32_t>(kFreeLane, owner(), 3) == 1) return;
        }
        role_means();
        secondZ = same_ball_side(farDepth) ? farDepth : nearDepth;
    } else {
        if (coverKind == kKindSpecial) {
            if (call_game<int32_t>(kCheckMatchOwner) == 0 && load<int8_t>(team + kTeamFlagsB) == 0) return;
            if (call_game<int32_t>(kKindFlagTest, static_cast<int32_t>(load<int8_t>(team + kTeamKind)), 3) != 0 &&
                call_game<int32_t>(kFreeLane, owner(), 12) == 0) {
                return;
            }
        }
        const uint32_t ballRecordSlot = context.address + kCtxBallRecord;
        excludedA = load<int32_t>(other + kTeamHolder);
        excludedB = load<int8_t>(load<uint32_t>(ballRecordSlot) + kBallHolder);
        const uint32_t holderAi = load<uint32_t>(ctx.player(load<int32_t>(other + kTeamHolder)) + kPlayerAi);
        if ((load<uint32_t>(holderAi + kAiFlags) & kFlagFree) != 0) {
            // The first listed member of the other team, before its holder, that is not on the ball, stands on the
            // ball's side and is markable.
            for (uint32_t i = 0; i < kSlotListLength; ++i) {
                const int32_t number = load<int32_t>(other + kTeamSlotList + 4 * i);
                if (number == load<int32_t>(other + kTeamHolder)) break;
                if (number == load<int8_t>(load<uint32_t>(ballRecordSlot) + kBallHolder)) continue;
                const uint32_t member = ctx.player(number);
                const bool above = load<float>(member + kPlayerZ) > 0.0f;
                if (load<int8_t>(team + (above ? kTeamSlotAbove : kTeamSlotBelow)) != ballSlot) continue;
                if ((load<uint32_t>(load<uint32_t>(member + kPlayerAi) + kAiFlags) & kFlagsMarkable) == 0) continue;
                candidate = number;
                break;
            }
        }
        if (load<int32_t>(ctx.state() + kStateMode) == 1 || (ballCell != kProbeHit && candidate == kNone)) {
            candidate = kNone;
            role_means();
            const float shallow = reach * kShallowScale;
            if (same_ball_side(nearDepth / 2.0f)) {
                firstZ = shallow;
                secondZ = 0.0f;
            } else {
                firstZ = 0.0f;
                secondZ = shallow;
            }
        } else {
            role_means();
            secondZ = same_ball_side(farDepth) ? farDepth : nearDepth;
        }
    }

    store<int32_t>(team + kTeamFirstAttacker, call_game<int32_t>(kNearestExcl2, otherIndex, excludedA, excludedB, 1,
                                                                 load<float>(team + kTeamPointX), firstZ));
    if (candidate == kNone) {
        const PushedWords pushed{team + kTeamSecondAttacker, 1, static_cast<uint32_t>(kNone)};
        const int32_t second =
            call_game<int32_t>(kNearestExcluding, otherIndex, excludedA, excludedB,
                               load<int32_t>(team + kTeamFirstAttacker), load<float>(team + kTeamPointX), secondZ);
        store<int32_t>(team + kTeamSecondAttacker, second);
    } else {
        store<int32_t>(team + kTeamSecondAttacker, candidate);
    }

    // Role bands from the side of the role means each attacker's z lies on (side byte 0 or 1).
    const uint32_t first = ctx.player(load<int32_t>(team + kTeamFirstAttacker));
    const uint32_t second = ctx.player(load<int32_t>(team + kTeamSecondAttacker));
    const auto side = [&](uint32_t player, uint32_t mean) {
        const bool above = load<float>(player + kPlayerZ) > load<float>(mean);
        return load<int8_t>(team + (above ? kTeamSlotAbove : kTeamSlotBelow));
    };
    if (side(first, meanB) == 0) {
        band[0] = 0;
        if (side(second, meanC) == 1)
            band[1] = 4;
        else if (side(second, meanB) == 1)
            band[1] = side(second, meanA) == 0 ? 1 : 3;
    } else if (side(first, meanC) == 1) {
        band[0] = 4;
        if (side(second, meanB) == 0)
            band[1] = 0;
        else if (side(second, meanC) == 0)
            band[1] = side(second, meanA) == 1 ? 3 : 1;
    } else if (side(second, meanC) == 1) {
        band[1] = 4;
        band[0] = side(first, meanA) == 0 ? 1 : 3;
    } else if (side(second, meanB) == 0) {
        band[1] = 0;
        band[0] = side(first, meanA) == 1 ? 3 : 1;
    } else if (side(first, meanA) == 0) {
        band[0] = 1;
        band[1] = 3;
    } else {
        band[0] = 3;
        band[1] = 1;
    }

    const auto role_number = [&](int32_t role) -> int32_t {
        if (load<int8_t>(team + kTeamUseFixedRoles) == 0) {
            const int8_t code = load<int8_t>(team + kTeamRoleCodes + static_cast<uint32_t>(role));
            return load<int8_t>(team + kTeamCodeSlots + static_cast<uint32_t>(static_cast<int32_t>(code)));
        }
        return load<int8_t>(team + kTeamFixedRoles + static_cast<uint32_t>(role));
    };
    // The first attacker's band moves to `role` when that role's player is nearer than the band's own player to the
    // point ahead of the attacker - or, for the controlled team, when the band's player is the linked one.
    const auto settle_first_band = [&]() {
        if (load<int32_t>(team + kTeamFirstAttacker) == kNone) return;
        const uint32_t attacker = ctx.player(load<int32_t>(team + kTeamFirstAttacker));
        const uint32_t attackerAi = load<uint32_t>(attacker + kPlayerAi);
        const int32_t firstBand = band[0];
        call_game<void>(kPolarOffset16, load<uint32_t>(attackerAi + kAiHeading), leadX, leadZ,
                        load<float>(attacker + kPlayerX), load<float>(attacker + kPlayerZ), kLeadDistance);
        const auto lead_distance = [&](uint32_t player) {
            return planar_distance(load<float>(player + kPlayerX) - load<float>(leadX),
                                   load<float>(player + kPlayerZ) - load<float>(leadZ));
        };
        const auto takes_over = [&](int32_t role) {
            const uint32_t taker = ctx.player(role_number(role));
            const uint32_t holder = ctx.player(role_number(firstBand));
            const float takerDistance = lead_distance(taker);
            const float holderDistance = lead_distance(holder);
            return holderDistance > takerDistance ||
                   (load<int8_t>(team) == load<int32_t>(ctx.state() + kStateControlledTeam) &&
                    load<int32_t>(team + kTeamLinkedNumber) == load<int8_t>(holder + kPlayerNumber));
        };
        const bool wing = firstBand == 0 || firstBand == 4;
        if (load<int8_t>(team + kTeamLineMode) != kLineModeInner) {
            if (wing && takes_over(kCentralRole)) band[0] = kCentralRole;
            return;
        }
        if (wing) {
            // The inner role next to the wing; the second band steps out of its way. (The original re-reads the
            // first band here; nothing in between can change it.)
            const int32_t inner = firstBand == 0 ? 1 : 3;
            const int32_t opposite = firstBand == 0 ? 3 : 1;
            if (takes_over(inner)) {
                band[0] = inner;
                if (band[1] == inner) band[1] = opposite;
            }
        } else if (load<int32_t>(team + kTeamLinkedNumber) != kNone) {
            const int32_t inner = load<int32_t>(team + kTeamLinkedSide) != 0 ? 1 : 3;
            const int32_t outer = load<int32_t>(team + kTeamLinkedSide) != 0 ? 0 : 4;
            if (band[1] == inner) {
                band[0] = inner;
                band[1] = outer;
            }
        } else if (band[1] == 3) {
            band[1] = 4;
        } else if (band[1] == 1) {
            band[1] = 0;
        }
    };
    settle_first_band();

    for (uint32_t i = 0; i < 2; ++i) {
        if (band[i] == kNone) continue;
        store<int32_t>(team + kTeamMarkers + 4 * i, role_number(band[i]));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C10140C, team_assign_attacker_marks, game::player::team_assign_attacker_marks)
