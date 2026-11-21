// The lead point of a pass: where the receiver should be met. It starts from the receiver's own aim point (its
// position, its AI point or the point the target pick gives), runs along a heading - towards the goal mouth when the
// receiver is in the area, else along the team's lane - for a reach given by the receiver's owner value, and is cut
// short where that run would cross the team's defended line.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFreeLane = 0x0C0E33BE;         // ai_point_is_free_lane(player, mode) -> 1 when the lane is free
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kOwnerValue = 0x0C0E45E4;       // player_owner_value(player) -> float
constexpr uint32_t kKindFlagTest = 0x0C10A056;     // player_kind_flag_test(kind, mask) -> non-zero when set
constexpr uint32_t kProbeCell = 0x0C100360;        // player_probe_cell(team, mode, x, z) -> 4 on a hit
constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z) -> one flag bit
constexpr uint32_t kStepToward = 0x0C05AB7C;       // s16_step_toward_masked(angle, target, step) -> angle
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, out a, out b, a, b, radius)
constexpr uint32_t kSegmentHit = 0x0C109D98;       // math_segment_intersection(out x, out z, 8 floats) -> 1 on a hit
constexpr uint32_t kPolarExtended = 0x0C0E4F38;    // player_polar_point_extended(player, angle, out x, out z, x, z, r)

// Fields of a player.
constexpr uint32_t kPlayerSlot = 12;       // s8
constexpr uint32_t kPlayerTeam = 14;       // s8: index into MatchContext::team
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;    // pointer: the AI state record

// Fields of the AI state record.
constexpr uint32_t kStateHeading = 52;       // word: current heading
constexpr uint32_t kStateAimHeading = 132;   // word: heading it aims along
constexpr uint32_t kStateKind = 176;         // s8
constexpr uint32_t kStateRequest = 180;      // word of request bits
constexpr uint32_t kStateProgressA = 248;    // float, compared with the other record's kStateProgressB
constexpr uint32_t kStateProgressB = 252;    // float
constexpr uint32_t kStatePoint = 524;        // x, z floats
constexpr uint32_t kStateTargetPoint = 576;  // x, z floats, written by the target-point pick

// Fields of a team record.
constexpr uint32_t kTeamZoneZ = 64;          // floats indexed by a zone byte (scaled by 3.285)
constexpr uint32_t kTeamScale = 76;          // float: the team's length scale
constexpr uint32_t kTeamLaneHeading = 92;    // word
constexpr uint32_t kTeamSideCodeLeft = 60;   // s8 codes; 3 and 2 are special
constexpr uint32_t kTeamSideCodeRight = 61;
constexpr uint32_t kTeamZoneUpper = 58, kTeamZoneLower = 59;  // s8 zone bytes
constexpr uint32_t kTeamFlag192 = 192;       // s8
constexpr uint32_t kTeamLineX = 876;         // float: x of the defended line

// Fields of other records.
constexpr uint32_t kMatchStateCode = 0;      // word
constexpr uint32_t kMatchStatePlayer = 80;   // word: a player index
constexpr uint32_t kMatchStateOther = 204;   // word: a player index
constexpr uint32_t kMatchStateFlag216 = 216;  // word
constexpr uint32_t kWorldFlag14680 = 14680;  // s8 of the world record

constexpr int8_t kSpecialSideCode = 3, kBlockedSideCode = 2;
constexpr int32_t kProbeHit = 4;
constexpr uint32_t kQuarterTurnLow = 12287, kQuarterTurnHigh = 20479;
constexpr uint32_t kHeadingStep = 10922;
constexpr uint32_t kMatchStateCode2 = 2;

constexpr float kBonus = 2.0f;
constexpr float kBonusTweak = 0.5f;
constexpr float kGoalMouthDepth = 0x1.3647aep+6f;   // 77.57 (0x429B23D7)
constexpr float kAreaDepthNear = 0x1.807ae0p+5f;    // 48.06 (0x42403D70)
constexpr float kAreaDepthFar = 41.5f;
constexpr float kLaneDepth = 51.875f;
constexpr float kZoneWidth = 0x1.a47ae0p+1f;        // 3.285 (0x40523D70)
constexpr float kHalfWidth = 34.0f;
constexpr float kMinSquaredDistance = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94)

float distance(float dx, float dz) {
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return kMinSquaredDistance > squared ? 0.0f : std::sqrt(squared);
}

int8_t side_code(uint32_t team, bool ahead) {
    return load<int8_t>(team + (ahead ? kTeamSideCodeLeft : kTeamSideCodeRight));
}

int32_t free_lane(uint32_t player) {
    constexpr uint32_t kLaneMode = 3;
    return call_game<int32_t>(kFreeLane, player, kLaneMode);
}

}  // namespace

// player_receiver_lead_point(passer, receiver, out x, out z): the lead point of a pass from player `passer` to
// player `receiver` (indices into MatchContext::player); see the top of the file.
void receiver_lead_point(uint32_t passerIndex, uint32_t receiverIndex, uint32_t outX, uint32_t outZ,
                         ContextPointer context) {
    constexpr uint32_t kFrameBytes = 84;  // six registers, fr12..fr15, pr and ten words of locals
    const GuestFrame frame(kFrameBytes);
    constexpr uint32_t kLocalLeadX = 0, kLocalLeadZ = 4, kLocalHitX = 8, kLocalHitZ = 12, kLocalLineX = 20;
    const MatchContext match(context);

    const uint32_t passer = match.player(static_cast<int32_t>(passerIndex));
    const uint32_t passerState = load<uint32_t>(passer + kPlayerState);
    const uint32_t team = match.team(load<int8_t>(passer + kPlayerTeam));
    const uint32_t receiver = match.player(static_cast<int32_t>(receiverIndex));
    const uint32_t receiverState = load<uint32_t>(receiver + kPlayerState);
    const auto receiver_slot = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(receiver + kPlayerSlot)));
    };

    // The receiver's aim point.
    enum class Aim { Position, StatePoint, Picked };
    Aim aim = Aim::Position;
    if (load<int8_t>(team + kTeamFlag192) != 0) {
        const float receiverX = load<float>(receiver + kPlayerX);
        const auto blocked = [&]() {
            return side_code(team, load<float>(passer + kPlayerX) > receiverX) == kSpecialSideCode &&
                   side_code(team, load<float>(receiverState + kStatePoint) > receiverX) == kBlockedSideCode;
        };
        const uint32_t matchState = match.state();
        if (load<uint32_t>(matchState + kMatchStatePlayer) != receiver_slot()) {
            if (!blocked() && (load<uint32_t>(matchState + kMatchStateFlag216) == 1 ||
                               free_lane(match.player(load<int32_t>(matchState + kMatchStatePlayer))) == 1)) {
                aim = Aim::StatePoint;
            }
        } else if (free_lane(receiver) != 0) {
            aim = Aim::Picked;
        } else {
            const float x = load<float>(receiver + kPlayerX);
            const bool special = side_code(team, load<float>(passer + kPlayerX) > x) == kSpecialSideCode;
            if (!special || side_code(team, load<float>(receiverState + kStatePoint) > x) != kBlockedSideCode) {
                aim = Aim::Picked;
            }
        }
    }
    float aimX = 0.0f, aimZ = 0.0f;
    if (aim == Aim::Position) {
        aimX = load<float>(receiver + kPlayerX);
        aimZ = load<float>(receiver + kPlayerZ);
    } else if (aim == Aim::StatePoint) {
        aimX = load<float>(receiverState + kStatePoint);
        aimZ = load<float>(receiverState + kStatePoint + 4);
    } else {
        call_game<void>(kPickTargetPoint, receiver);
        aimX = load<float>(receiverState + kStateTargetPoint);
        aimZ = load<float>(receiverState + kStateTargetPoint + 4);
    }

    // The reach, and the bonus it may be limited to.
    float reach = call_game<float>(kOwnerValue, receiver);
    float bonus = kBonus;
    if (load<int8_t>(match.world() + kWorldFlag14680) == 1 &&
        load<uint32_t>(match.state() + kMatchStatePlayer) == receiverIndex) {
        const int32_t turn = static_cast<int16_t>(load<uint32_t>(passerState + kStateHeading) -
                                                  load<uint32_t>(passerState + kStateAimHeading));
        const uint32_t magnitude = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
        const float tweak = load<uint32_t>(match.state() + kMatchStateFlag216) == 1 &&
                                    load<float>(passerState + kStateProgressA) >
                                        load<float>(receiverState + kStateProgressB)
                                ? -kBonusTweak
                                : kBonusTweak;
        if (static_cast<int32_t>(magnitude) > static_cast<int32_t>(kQuarterTurnLow)) {
            if (static_cast<int32_t>(magnitude) >= static_cast<int32_t>(kQuarterTurnHigh)) bonus = bonus + tweak;
        } else {
            bonus = bonus - tweak;
        }
    }
    if (load<uint32_t>(match.state() + kMatchStatePlayer) == receiverIndex &&
        load<float>(receiverState + kStateProgressB) > load<float>(passerState + kStateProgressA)) {
        const float apart = distance(load<float>(passer + kPlayerX) - aimX, load<float>(passer + kPlayerZ) - aimZ);
        if (reach > apart) reach = bonus > apart ? bonus : apart;
    }

    // The heading of the run.
    uint32_t heading;
    const auto kind_flag = [&]() {
        const int32_t kind = load<int8_t>(receiverState + kStateKind);
        return call_game<int32_t>(kKindFlagTest, static_cast<uint32_t>(kind), 12u) != 0;
    };
    if ((load<uint32_t>(receiverState + kStateRequest) & 0x82) != 0 && kind_flag()) {
        heading = load<uint32_t>(team + kTeamLaneHeading);
    } else {
        constexpr uint32_t kProbeMode = 2;
        float dx = 0.0f, dz = 0.0f;
        if (call_game<int32_t>(kProbeCell, team, kProbeMode, aimX, aimZ) == kProbeHit) {
            // In the area: towards the goal mouth.
            const float half = load<float>(team + kTeamScale) * kGoalMouthDepth / kBonus;
            dz = 0.0f - aimZ;
            const bool near = side_code(team, load<float>(receiver + kPlayerX) > half) == kSpecialSideCode;
            dx = load<float>(team + kTeamScale) * (near ? kAreaDepthNear : kAreaDepthFar) - aimX;
        } else {
            // Elsewhere: along the team's lane, at the zone of the receiver's side of the pitch.
            const int8_t zone = load<int8_t>(team + (load<float>(receiver + kPlayerZ) > 0.0f ? kTeamZoneUpper
                                                                                               : kTeamZoneLower));
            const float laneX = load<float>(team + kTeamZoneZ + 12) * kLaneDepth;
            const float laneZ = load<float>(team + kTeamZoneZ + 4 * static_cast<uint32_t>(zone)) * kZoneWidth;
            store<float>(frame[28], laneX);
            store<float>(frame[24], laneZ);
            dz = laneZ - aimZ;
            dx = load<float>(frame[28]) - aimX;
        }
        const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
        heading = static_cast<uint16_t>(call_game<uint32_t>(routine, dx, dz));
    }

    // While the receiver is marked into a tight spot, turn towards its aim heading and keep the run short.
    if (load<int8_t>(team + kTeamFlag192) == 1 && (load<uint32_t>(receiverState + kStateRequest) & 0xC) != 0) {
        const uint32_t matchState = match.state();
        store<uint32_t>(frame[16], matchState);
        const uint32_t namedPlayer = match.player(load<int32_t>(matchState + kMatchStatePlayer));
        const uint32_t named = load<uint32_t>(namedPlayer + kPlayerState);
        if (load<uint32_t>(matchState + kMatchStateFlag216) == 1 ||
            (call_game<uint32_t>(kClassifyPoint, team, load<float>(named + kStatePoint),
                                 load<float>(named + kStatePoint + 4)) &
             0x80) != 0) {
            heading = call_game<uint32_t>(kStepToward, heading, load<uint32_t>(receiverState + kStateAimHeading),
                                          kHeadingStep);
            if (reach > bonus) reach = bonus;
        }
    }

    // Cut the run where it crosses the defended line.
    const uint32_t matchState = match.state();
    if (load<uint32_t>(matchState + kMatchStateCode) != kMatchStateCode2 &&
        load<uint32_t>(matchState + kMatchStatePlayer) != receiver_slot() &&
        load<uint32_t>(matchState + kMatchStateOther) != receiver_slot() &&
        side_code(team, load<float>(passer + kPlayerX) > load<float>(receiver + kPlayerX)) == kSpecialSideCode) {
        const float lineX = load<float>(team + kTeamLineX);
        store<float>(frame[kLocalLineX], lineX);
        call_game<void>(kPolarOffset, heading, frame[kLocalLeadX], frame[kLocalLeadZ], aimX, aimZ, reach);
        const int32_t hit = call_game<int32_t>(kSegmentHit, frame[kLocalHitX], frame[kLocalHitZ], lineX, kHalfWidth,
                                               lineX, -kHalfWidth, load<float>(receiver + kPlayerX),
                                               load<float>(receiver + kPlayerZ), load<float>(frame[kLocalLeadX]),
                                               load<float>(frame[kLocalLeadZ]));
        if (hit == 1) {
            const float toLine = distance(load<float>(receiver + kPlayerX) - load<float>(frame[kLocalHitX]),
                                          load<float>(receiver + kPlayerZ) - load<float>(frame[kLocalHitZ]));
            if (toLine > bonus && reach > toLine) reach = toLine;
        }
    }

    call_game<void>(kPolarExtended, passer, heading, frame[kLocalLeadX], frame[kLocalLeadZ], aimX, aimZ, reach);
    store<uint32_t>(outX, load<uint32_t>(frame[kLocalLeadX]));
    store<uint32_t>(outZ, load<uint32_t>(frame[kLocalLeadZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0CA3CE, player_receiver_lead_point, game::player::receiver_lead_point)
