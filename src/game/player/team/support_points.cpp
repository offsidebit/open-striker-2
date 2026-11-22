// The team's two support points: once per frame and per side, the team's lead player (team +776) has its AI target
// point picked, and two points are laid out on a circle around that target - at a direction chosen from where the
// target lies on the pitch, at a radius from the player's level. Points that would fall beyond the side line are
// pulled back onto it. Then the nearby team mates (by the map's zone lists, plus the team's pending, target and
// marking players) are ranked for each point, and the best player for each one is stored in the points record.
//
// Points record (r4 of the original): x +56/+60, z +64/+68, angle words +72/+76 and the chosen player indices
// +48/+52 (-2 = nobody), one of each per point.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game functions called from here.
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;   // player_ai_pick_target_point(player)
constexpr uint32_t kClassifyPoint = 0x0C100564;     // player_classify_point(team, x, z) -> one flag bit
constexpr uint32_t kProbeCell = 0x0C100360;         // player_probe_cell(team, mode, x, z) -> 4 on a hit
constexpr uint32_t kDistanceBand = 0x0C1003FC;      // player_distance_band(team, distance) -> 0..3
constexpr uint32_t kMapCellFlags = 0x0C0E17F2;      // map_cell_flags_at(side, cell) -> s8 zone code
constexpr uint32_t kPointIsFreeLane = 0x0C0E33BE;   // ai_point_is_free_lane(player, lane) -> 1 when free
constexpr uint32_t kFacingAngleCode = 0x0C1001FC;   // player_facing_angle_code(team, direction) -> angle word
constexpr uint32_t kKindFlagTest = 0x0C10A056;      // player_kind_flag_test(code, kind) -> non-zero when set
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;       // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kSegmentHit = 0x0C109D76;        // math_segment_hit_bool(8 floats: two segments) -> 0/1
constexpr uint32_t kAsinAngle = 0x0C026F40;         // math_asin_u16(ratio) -> 16-bit angle
constexpr uint32_t kPairZoneCheck = 0x0C1071F4;     // ai_pair_zone_check(points, player, mate, point) -> 0/1
constexpr uint32_t kCompareSlotAngle = 0x0C107100;  // player_compare_slot_angle(points, player index, point)

constexpr int32_t kNobody = -2;

// Match context: word +0x14 points to a record whose s8 +126 is a player index (-2 = none).
constexpr uint32_t kCtxPlayerRecord = 0x14, kRecordPlayer = 126;

// Match state record (MatchContext::state).
constexpr uint32_t kStateTimer = 184;       // word: the step runs once it reaches kStateTimerStart
constexpr int32_t kStateTimerStart = 120;
constexpr uint32_t kStateAimMode = 216;     // word: 1 = aim the points at the team's reference point

// Team record.
constexpr uint32_t kTeamSideAhead = 58, kTeamSideBehind = 59;  // s8 side codes for a target with z > 0 / z <= 0
constexpr uint32_t kTeamLineByCode = 64;   // floats indexed by a side code: the side line's z, in units of 33.5
constexpr uint32_t kTeamAimX = 72;         // float: x of the reference point, in units of 41.5
constexpr uint32_t kTeamKind = 180;        // s8: selects the kind bit tested on the distance band
constexpr uint32_t kTeamZoneLists = 526;   // 4 s8 player indices per zone code, -2 ends a list early
constexpr uint32_t kTeamPending = 558;     // s8 player index, -2 = none
constexpr uint32_t kTeamMarkPlayer = 624;  // word: player index, used while kTeamMarkSlot is not 4
constexpr uint32_t kTeamMarkSlot = 628;    // s8; 4 = none
constexpr uint32_t kTeamTarget = 632;      // word: player index, -2 = none
constexpr uint32_t kTeamTargetSide = 640;  // word: compared with the target's side code
constexpr uint32_t kTeamLead = 776;        // word: index of the player the points are built for

// Player record.
constexpr uint32_t kPlayerNumber = 12;     // s8: the index stored as a chosen player
constexpr uint32_t kPlayerActive = 13;     // s8: 0 = no points this frame
constexpr uint32_t kPlayerSide = 14;       // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerOwner = 0xD00;

// Owner record (+0xD00 of a player).
constexpr uint32_t kOwnerCell = 124;       // word: the player's map cell
constexpr uint32_t kOwnerLevel = 252;      // float
constexpr uint32_t kOwnerRank = 178;       // s8: 3, 2/1 or other select the radius bonus
constexpr uint32_t kOwnerAimX = 524, kOwnerAimZ = 528;
constexpr uint32_t kOwnerTargetX = 576, kOwnerTargetZ = 580;

// Points record.
constexpr uint32_t kPointPlayer = 48, kPointX = 56, kPointZ = 64, kPointAngle = 72;
constexpr int32_t kPointCount = 2;

// Pitch geometry: the side line runs from x = +52.5 to x = -52.5.
constexpr float kHalfLength = 52.5f;
constexpr float kLineUnit = 33.5f;
constexpr float kAimUnit = 41.5f;
constexpr float kWideZ = 27.05f;            // 0x41D86666: beyond it the direction is re-chosen by side
constexpr float kMinSquared = 0x1.ad7f28p-24f;  // 0x33D6BF94, just below 1e-7: shorter vectors have length 0

// Radius: (level - 10) / 10, +-2 by direction and probe, clamped to 0..6, plus a bonus.
constexpr float kLevelOffset = -10.0f, kLevelScale = 10.0f;
constexpr float kRadiusStep = 2.0f;         // the original builds it as 1 + 1
constexpr float kMaxRadius = 6.0f;
constexpr float kBonusLarge = 10.0f, kBonusMedium = 8.0f, kBonusSmall = 6.0f;
constexpr int32_t kProbeHit = 4;

// Ranking of a mate for a point: 0.2 of the distance from its aim point plus 0.8 of its own distance.
constexpr float kAimWeight = 0x1.999998p-3f;     // 0x3E4CCCCC
constexpr float kPlayerWeight = 0x1.999998p-1f;  // 0x3F4CCCCC
constexpr float kNoScore = 250000.0f;

// Quarter turns of the 16-bit angle, as the original compares them.
constexpr int32_t kQuarter = 16383, kHalf = 32767, kThreeQuarters = 49151;

// Classification flags of player_classify_point.
constexpr uint32_t kClassAhead = 16, kClassNear = 8, kClassMiddle = 4, kClassFlank = 128, kClassBack = 2;

// Angle offsets of the two points from the base direction (16-bit angles; the two are a quarter turn apart).
struct Spread {
    int32_t first, second;
};
constexpr Spread kNoSpread{0, 0};
constexpr Spread kSpread22{4095, -12287};      // 22.5 / -67.5 degrees
constexpr Spread kSpread22Back{-4095, 12287};
constexpr Spread kSpread30{5461, -10922};      // 30 / -60 degrees
constexpr Spread kSpread30Back{-5461, 10922};
constexpr Spread kSpread15{2730, -13653};      // 15 / -75 degrees
constexpr Spread kSpread15Back{-2730, 13653};

uint32_t angle16(int32_t angle) { return static_cast<uint32_t>(angle) & 0xFFFF; }

// Length of (dx, dz), 0 below the game's minimum square.
float guarded_length(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinSquared > squared ? 0.0f : std::sqrt(squared);
}

float player_distance_from(uint32_t player, float x, float z) {
    return guarded_length(load<float>(player + kPlayerX) - x, load<float>(player + kPlayerZ) - z);
}

// The mates considered for each point: up to 4 from the zone list plus up to 3 extra players.
struct MateLists {
    int8_t mates[kPointCount][7];
    int32_t count[kPointCount];

    // Adds `mate` (compared as a full word against the stored bytes) to every list that lacks it.
    void add_unique(int32_t mate) {
        for (int32_t point = 0; point < kPointCount; ++point) {
            bool present = false;
            for (int32_t i = 0; i < count[point]; ++i) {
                if (mates[point][i] == mate) {
                    present = true;
                    break;
                }
            }
            if (!present) mates[point][count[point]++] = static_cast<int8_t>(mate);
        }
    }
};

// The direction code (0..7, or a map value passed through) for the target. The codes come in pairs mirrored by the
// side code: 0/2, 3/4 and 5/7. Some tests check the side code for non-zero, others for exactly 1.
int32_t choose_direction(uint32_t player, uint32_t classification, int32_t cell, int32_t side) {
    const auto inner = [&] { return side != 0 ? 0 : 2; };
    const auto middle = [&] { return side != 0 ? 3 : 4; };
    const auto outer = [&] { return side != 0 ? 5 : 7; };

    if (classification == kClassAhead || classification == kClassNear) {
        switch (cell) {
            case 1:
            case 0:
            case 2: return inner();
            case 3:
            case 4: return middle();
            default: return outer();
        }
    }
    if (classification == kClassMiddle) return outer();

    int32_t direction = cell;
    if (call_game<int32_t>(kPointIsFreeLane, player, 7) == 1) {
        switch (cell) {
            case 3: direction = 0; break;
            case 4: direction = 2; break;
            case 5: direction = 3; break;
            case 7: direction = 4; break;
            default: break;  // any other map value is kept
        }
    } else if (call_game<int32_t>(kPointIsFreeLane, player, 8) == 1) {
        if (cell == 1 || cell == 0 || cell == 2) {
            if (classification == kClassFlank || classification == kClassBack) {
                direction = middle();
            } else {
                direction = side != 0 ? 4 : 3;
            }
        } else {
            direction = outer();
        }
    } else {
        direction = outer();
    }

    // Far from the pitch's length axis the direction is re-chosen from the side code.
    const float z = load<float>(player + kPlayerZ);
    const float distance = 0.0f > z ? -z : z;
    if (!(distance > kWideZ)) return direction;
    switch (direction) {
        case 1:
        case 0: return inner();
        case 2: return side == 1 ? 0 : 2;
        case 3: return middle();
        case 4: return side == 1 ? 3 : 4;
        case 5: return side != 0 ? 5 : 7;
        case 7: return side == 1 ? 5 : 7;
        default: return outer();
    }
}

// The spread of the two points for a facing direction (the original tests the codes in the order 1, 0, 2, 3, 4,
// 5, 7). Codes 3..7 consult the kind bits of the distance band.
Spread choose_spread(int32_t direction, int32_t side, uint32_t probe, int32_t band, uint32_t kind) {
    const auto kind_set = [&](uint32_t bit) { return call_game<int32_t>(kKindFlagTest, band, bit) != 0; };
    const bool probeHit = probe == kProbeHit;

    switch (direction) {
        case 1:
            if (probeHit) return side == 0 ? kSpread22Back : kSpread22;
            return side == 0 ? kSpread30Back : kSpread30;
        case 0: return probeHit ? kSpread22Back : kSpread30Back;
        case 2: return probeHit ? kSpread22 : kSpread30;
        case 3: return kind_set(3) ? kSpread15 : kSpread22;
        case 4: return kind_set(3) ? kSpread15Back : kSpread22Back;
        case 5: return kind_set(kind) ? kSpread15 : kSpread22;
        case 7: return kind_set(kind) ? kSpread15Back : kSpread22Back;
        default:
            if (kind_set(kind)) return side != 0 ? kSpread22Back : kSpread22;
            return side != 0 ? kSpread30Back : kSpread30;
    }
}

// The base angle with the quadrant correction that brings a point back onto the side line: `offset` is the asin of
// the target's distance to the line over the radius.
uint32_t fold_onto_line(int32_t angle, int32_t offset) {
    if (angle < kQuarter) return angle16(kQuarter - offset);
    if (angle < kHalf) return angle16(offset + kQuarter);
    if (angle < kThreeQuarters) return angle16(kThreeQuarters - offset);
    return angle16(offset + kThreeQuarters);
}

}  // namespace

// team_entry_update_target_point @0C1061A8: see the file comment. `points` is the team's points record, `side` the
// team index (byte). Point 1's angle is point 0's final angle plus the second spread offset.
void team_entry_update_target_point(uint32_t points, uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 156;  // r8..r13, fr12..fr15, pr and 112 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    const uint32_t player = ctx.player(load<int32_t>(team + kTeamLead));
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    if (load<int32_t>(ctx.state() + kStateTimer) < kStateTimerStart) return;
    if (load<int8_t>(player + kPlayerActive) == 0) return;

    call_game(kPickTargetPoint, player);
    const float x = load<float>(owner + kOwnerTargetX);
    const float z = load<float>(owner + kOwnerTargetZ);
    const uint32_t classification = call_game<uint32_t>(kClassifyPoint, team, x, z);
    const int32_t sideCode = load<int8_t>(team + (z > 0.0f ? kTeamSideAhead : kTeamSideBehind));
    const uint32_t probe = call_game<uint32_t>(kProbeCell, team, 2, x, z) & 0xFF;
    const int32_t band = call_game<int32_t>(kDistanceBand, team, x);
    const int32_t cell = static_cast<int8_t>(call_game<uint32_t>(
        kMapCellFlags, static_cast<int32_t>(load<int8_t>(player + kPlayerSide)), load<uint32_t>(owner + kOwnerCell)));
    const int32_t direction = choose_direction(player, classification, cell, sideCode);

    // Base direction: towards the team's reference point, or the facing angle of the direction code.
    uint32_t baseAngle;
    Spread spread;
    if (load<int32_t>(ctx.state() + kStateAimMode) == 1 || (classification & kClassAhead) != 0) {
        const float dx = load<float>(team + kTeamAimX) * kAimUnit - load<float>(player + kPlayerX);
        const float dz = -load<float>(player + kPlayerZ) + 0.0f;  // turns -0 into +0
        baseAngle = angle16(context_angle(context, dx, dz));
        spread = kNoSpread;
    } else {
        // The team's kind byte (read before the facing call, as the original does) picks the kind bit tested on
        // the distance band.
        const int8_t teamKind = load<int8_t>(team + kTeamKind);
        const uint32_t kind = teamKind == 0 ? 7 : teamKind == 1 ? 3 : 1;
        baseAngle = call_game<uint32_t>(kFacingAngleCode, team, direction);
        spread = choose_spread(direction, sideCode, probe, band, kind);
    }

    float radius = (load<float>(owner + kOwnerLevel) + kLevelOffset) / kLevelScale;
    if (direction == 1 || direction == 0 || direction == 2 || direction == 3 || direction == 4) {
        if (probe != kProbeHit) radius = radius + kRadiusStep;
    } else {
        radius = radius - kRadiusStep;
    }
    radius = 0.0f > radius ? 0.0f : (radius > kMaxRadius ? kMaxRadius : radius);
    if (classification == kClassAhead) {
        radius = radius + kBonusLarge;
    } else if (classification == kClassNear) {
        radius = radius + kBonusMedium;
    } else if (classification == kClassMiddle) {
        radius = radius + kBonusSmall;
    } else {
        const int8_t rank = load<int8_t>(owner + kOwnerRank);
        radius = radius + (rank == 3 ? kBonusLarge : (rank == 2 || rank == 1) ? kBonusMedium : kBonusSmall);
    }

    // The side line on the target's side, and the target's distance to it.
    const int32_t lineCode = load<int8_t>(team + (z > 0.0f ? kTeamSideAhead : kTeamSideBehind));
    const float lineZ = load<float>(team + kTeamLineByCode + 4 * lineCode) * kLineUnit;
    const float lineGap = z - lineZ;

    // Lays out one point on the circle; when the path from the target crosses the side line, the angle is folded
    // so the point lands on the line.
    const auto place_point = [&](int32_t point) {
        const uint32_t angleAt = points + kPointAngle + 4 * point;
        const uint32_t xAt = points + kPointX + 4 * point, zAt = points + kPointZ + 4 * point;
        call_game(kPolarOffset, load<uint32_t>(angleAt), xAt, zAt, x, z, radius);
        if (call_game<int32_t>(kSegmentHit, kHalfLength, lineZ, -kHalfLength, lineZ, x, z, load<float>(xAt),
                               load<float>(zAt)) != 1) {
            return;
        }
        const float gap = guarded_length(0.0f, lineGap);
        const int32_t offset = static_cast<int16_t>(call_game<uint32_t>(kAsinAngle, gap / radius));
        store<uint32_t>(angleAt, fold_onto_line(load<int32_t>(angleAt), offset));
        call_game(kPolarOffset, load<uint32_t>(angleAt), xAt, zAt, x, z, radius);
    };
    store<uint32_t>(points + kPointAngle, angle16(static_cast<int32_t>(baseAngle) + spread.first));
    place_point(0);
    store<uint32_t>(points + kPointAngle + 4, angle16(load<int32_t>(points + kPointAngle) + spread.second));
    place_point(1);

    // Mates for each point: the zone list that map_cell_flags_at picks for the point's angle word (the same
    // lookup as for the owner's cell above).
    MateLists lists{};
    for (int32_t point = 0; point < kPointCount; ++point) {
        const int32_t zone = static_cast<int8_t>(
            call_game<uint32_t>(kMapCellFlags, static_cast<int32_t>(load<int8_t>(player + kPlayerSide)),
                                load<uint32_t>(points + kPointAngle + 4 * point)));
        const uint32_t list = team + kTeamZoneLists + 4 * zone;
        for (uint32_t i = 0; i < 4; ++i) {
            const int8_t mate = load<int8_t>(list + i);
            if (mate == kNobody) break;
            lists.mates[point][lists.count[point]++] = mate;
        }
    }

    // The pending player: taken from the context's record when within reach, and - as the original has it -
    // dropped when within reach once set.
    const float reach = radius * 2.0f;
    if (load<int8_t>(team + kTeamPending) == kNobody) {
        const uint32_t record = load<uint32_t>(context.address + kCtxPlayerRecord);
        const int32_t candidate = load<int8_t>(record + kRecordPlayer);
        if (candidate != kNobody && load<int8_t>(player + kPlayerNumber) != candidate &&
            reach > player_distance_from(ctx.player(candidate), x, z)) {
            store<int8_t>(team + kTeamPending,
                          load<int8_t>(load<uint32_t>(context.address + kCtxPlayerRecord) + kRecordPlayer));
        }
    } else if (reach > player_distance_from(ctx.player(load<int8_t>(team + kTeamPending)), x, z)) {
        store<int8_t>(team + kTeamPending, kNobody);
    }
    if (load<int8_t>(team + kTeamPending) != kNobody) lists.add_unique(load<int8_t>(team + kTeamPending));

    const int32_t target = load<int32_t>(team + kTeamTarget);
    if (target != kNobody && load<int32_t>(team + kTeamTargetSide) == sideCode &&
        reach > player_distance_from(ctx.player(target), x, z)) {
        lists.add_unique(target);
    }
    if (load<int8_t>(team + kTeamMarkSlot) != 4) {
        const int32_t marker = load<int32_t>(team + kTeamMarkPlayer);
        if (reach > player_distance_from(ctx.player(marker), x, z)) lists.add_unique(marker);
    }

    // Rank the mates of each point; keep the best two (lowest score).
    int8_t best[kPointCount][2];
    float bestScore[kPointCount][2] = {};
    for (int32_t point = 0; point < kPointCount; ++point) {
        const auto score_of = [&](uint32_t mate) {
            const float pointX = load<float>(points + kPointX + 4 * point);
            const float pointZ = load<float>(points + kPointZ + 4 * point);
            const uint32_t mateOwner = load<uint32_t>(mate + kPlayerOwner);
            const float aimX = load<float>(mateOwner + kOwnerAimX);
            const float aimZ = load<float>(load<uint32_t>(mate + kPlayerOwner) + kOwnerAimZ);
            const float fromAim = guarded_length(aimX - pointX, aimZ - pointZ) * kAimWeight;
            return kPlayerWeight * player_distance_from(mate, pointX, pointZ) + fromAim;
        };
        best[point][0] = best[point][1] = kNobody;
        if (lists.count[point] == 0) continue;
        if (lists.count[point] == 1) {
            const uint32_t mate = ctx.player(lists.mates[point][0]);
            if (call_game<int32_t>(kPairZoneCheck, points, player, mate, point) != 1) continue;
            bestScore[point][0] = score_of(mate);
            best[point][0] = load<int8_t>(mate + kPlayerNumber);
            continue;
        }
        bestScore[point][0] = bestScore[point][1] = kNoScore;
        for (int32_t i = 0; i < lists.count[point]; ++i) {
            const uint32_t mate = ctx.player(lists.mates[point][i]);
            if (call_game<int32_t>(kPairZoneCheck, points, player, mate, point) != 1) continue;
            const float score = score_of(mate);
            if (bestScore[point][0] > score) {
                best[point][1] = best[point][0];
                bestScore[point][1] = bestScore[point][0];
                best[point][0] = load<int8_t>(mate + kPlayerNumber);
                bestScore[point][0] = score;
            } else if (bestScore[point][1] > score) {
                best[point][1] = load<int8_t>(mate + kPlayerNumber);
                bestScore[point][1] = score;
            }
        }
    }

    // One player per point; when both points want the same one, the point that ranks it worse takes its second.
    const int32_t first = best[0][0], second = best[1][0];
    if (first != kNobody && second == kNobody) {
        store<int32_t>(points + kPointPlayer, first);
    } else if (first == kNobody && second != kNobody) {
        store<int32_t>(points + kPointPlayer + 4, second);
    } else if (first != kNobody && second != kNobody) {
        if (first != second) {
            store<int32_t>(points + kPointPlayer, first);
            store<int32_t>(points + kPointPlayer + 4, second);
        } else if (bestScore[1][0] > bestScore[0][0]) {
            store<int32_t>(points + kPointPlayer, best[0][0]);
            store<int32_t>(points + kPointPlayer + 4, best[1][1]);
        } else {
            store<int32_t>(points + kPointPlayer + 4, best[1][0]);
            store<int32_t>(points + kPointPlayer, best[0][1]);
        }
    }

    // The team's target player blocks a point whose angle it already covers.
    if (load<int32_t>(team + kTeamTarget) == kNobody) return;
    for (int32_t point = 0; point < kPointCount; ++point) {
        if (call_game<int32_t>(kCompareSlotAngle, points, load<int32_t>(team + kTeamTarget), point) == 1) {
            store<int32_t>(points + kPointPlayer + 4 * point, kNobody);
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1061A8, team_entry_update_target_point, game::player::team_entry_update_target_point)
