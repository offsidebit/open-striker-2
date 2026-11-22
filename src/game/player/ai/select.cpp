// Heading choice for a player's AI record (0C0E3622) and the "is the picked point a free lane" test it relies on
// (0C0E33BE).
#include "abi.h"
#include "guest.h"
#include "player/ai/records.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

using layout::PlayerRecord;
using layout::TeamRecord;

constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kCombinedZone = 0x0C1004C0;     // player_combined_zone(team, x, z) -> 0..3 or other
constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z) -> class bits
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, x0, z0, distance)
constexpr uint32_t kLaneBlocked = 0x0C0E1936;      // player_nearest_in_lane(side, 1, x0, z0, x1, z1, margin, factor) -> -2
constexpr uint32_t kStepToward = 0x0C05AB7C;       // s16_step_toward_masked(from, to, max step) -> u16
constexpr uint32_t kGetAxisValue = 0x0C0C9A04;     // player_get_axis_value(ai) -> s8
constexpr uint32_t kFreeLane = 0x0C0E33BE;

// Fields of the AI record.
constexpr uint32_t kAiHeading = 0x84;        // word (u16 heading in the low half)
constexpr uint32_t kAiFacing = 0x7C;         // s16: current facing
constexpr uint32_t kAiAimHeading = 0xF4;     // s16: heading towards the picked point
constexpr uint32_t kAiPointX = 0x240, kAiPointZ = 0x244;  // the point picked by player_ai_pick_target_point

// The heading halfway from `heading` to the AI record's aim heading (the signed 16-bit difference halved, rounded
// towards zero).
uint32_t half_way_heading(uint32_t ai, uint32_t heading) {
    const int32_t difference =
        static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiAimHeading)) - heading);
    return (static_cast<uint32_t>(difference / 2) + heading) & 0xFFFF;
}

// |a - b| of two 16-bit headings, as the game computes it: the signed 16-bit difference, negated when negative,
// taken as an unsigned 16-bit value.
int32_t heading_distance(int16_t a, int16_t b) {
    const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
    return static_cast<int32_t>(static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF);
}

}  // namespace

// Whether the point the AI picks for the player is a free lane (0C0E33BE). The team's zone of the point (0..3) must
// be enabled in `zoneMask` (bit 1 << zone); the zone gives the probe distance (3, 4, 5, 6), the allowed turn away from
// the team heading (+0x58) and the lane factor. The aim heading must be within a quarter turn of the facing, the team
// heading within the zone's turn of it; then the point is free when the match flags it (state +0xD8 == 1 and the
// point's class has a bit of 0x1C) or when no opponent blocks the lane to the probe point in the team heading.
int32_t ai_point_is_free_lane(uint32_t player, uint32_t zoneMask, ContextPointer context) {
    struct ZoneRule {
        uint32_t maskBit;
        float distance;
        int32_t maxTurn;
        float factor;
    };
    static const ZoneRule kZoneRules[] = {
        {0x1, 3.0f, 0x3FFF, 1.25f},
        {0x2, 4.0f, 0x2FFF, 1.5f},
        {0x4, 5.0f, 0x1FFF, 1.75f},
        {0x8, 6.0f, 0x1FFF, 2.0f},
    };
    constexpr uint32_t kTeamHeading = 0x58;        // s16 / word in the team record
    constexpr int32_t kMaxFacingTurn = 0x3FFF;
    constexpr uint32_t kStateFlagged = 0xD8;       // word in the match state
    constexpr uint32_t kFlaggedClasses = 0x1C;
    constexpr int32_t kNotBlocked = -2;
    const float kLaneMargin = float_from_bits(0xBECCCCCC);  // -0.4, one ulp below -0.4f in magnitude
    constexpr uint32_t kSavedBytes = 44;           // six registers, fr12..fr15 and the return address
    constexpr uint32_t kLocalBytes = 12;           // the zone mask and the probe point
    constexpr uint32_t kLocalMask = 0, kLocalX = 4, kLocalZ = 8;

    const PlayerRecord self(player);
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    store<uint32_t>(frame[kLocalMask], zoneMask);
    const uint32_t team = ctx.team(self.side());
    const uint32_t ai = self.ai();
    call_game<void>(kPickTargetPoint, player);
    const float x = load<float>(ai + kAiPointX);
    const float z = load<float>(ai + kAiPointZ);

    const uint32_t zone = call_game<uint32_t>(kCombinedZone, team, x, z);
    if (zone > 3) return 0;
    const ZoneRule& rule = kZoneRules[zone];
    if ((load<uint32_t>(frame[kLocalMask]) & rule.maskBit) == 0) return 0;

    if (heading_distance(load<int16_t>(ai + kAiAimHeading), load<int16_t>(ai + kAiFacing)) > kMaxFacingTurn) return 0;
    if (heading_distance(load<int16_t>(team + kTeamHeading), load<int16_t>(ai + kAiFacing)) > rule.maxTurn) return 0;

    const uint32_t pointClass = call_game<uint32_t>(kClassifyPoint, team, x, z);
    if (load<uint32_t>(ctx.state() + kStateFlagged) == 1 && (pointClass & kFlaggedClasses) != 0) return 1;

    call_game<void>(kPolarOffset, load<uint32_t>(team + kTeamHeading), frame[kLocalX], frame[kLocalZ], x, z,
                    rule.distance);
    const int32_t blocker =
        call_game<int32_t>(kLaneBlocked, static_cast<int32_t>(load<int8_t>(player + 0x0F)), 1u, x, z,
                           load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]), kLaneMargin, rule.factor);
    return blocker == kNotBlocked ? 1 : 0;
}

// Steps the AI record's zone counter (`counter`, a byte kept between 0 and 10) for the team step routine
// (0C0C9A62). For a team whose list flag is 0 the counter grows when the active player belongs to the world's
// controlling side (+0x38B4) and its picked point is a free lane in the far zones. For the other team it shrinks
// when the team takes part (+0x7D not 1, the match state's +0x34 not the team's id, +0x2DD clear), the record's slot
// byte (+0x11, or +0x13 for a team with +0x7C set) matches the team's lane byte for the half the ball is in, and the
// player is on the side of the line +0x40/+0x44 x 22.67 that the team's half flag names.
void ai_step_zone_counter(uint32_t ai, uint32_t counter, ContextPointer context) {
    constexpr uint32_t kAiSide = 0x0C;           // s8: side, index into MatchContext::team
    constexpr uint32_t kStateActiveSlot = 0x50;  // word in the match state: index of the active player
    constexpr uint32_t kStateTeamId = 0x34;      // word in the match state
    constexpr uint32_t kWorldSide = 0x38B4;      // word in the world record: a side
    constexpr uint32_t kWorldBallSide = 0x3968;  // float in the world record: positive in one half
    constexpr uint32_t kTeamId = 0x00;           // s8 in the team record
    constexpr uint32_t kTeamOut = 0x7D;          // s8: 1 = not taking part
    constexpr uint32_t kTeamBlocked = 0x2DD;     // s8: nonzero = not taking part
    constexpr uint32_t kTeamSlotSource = 0x7C;   // s8: selects the record's slot byte
    constexpr uint32_t kAiSlotA = 0x11, kAiSlotB = 0x13;
    constexpr uint32_t kTeamHalfA = 0x3A, kTeamHalfB = 0x3B;  // s8 half flags of the team
    constexpr uint32_t kTeamLanes = 0x82;        // s8 lane bytes, indexed 0 or 2
    constexpr uint32_t kTeamLines = 0x40;        // floats, indexed 0 or 1
    const float kLineScale = 0x1.6AAAAAp+4f;     // 22.666666 (0x41B55555)
    constexpr uint32_t kFarZones = 12;
    constexpr int8_t kCounterMax = 10;
    constexpr uint32_t kSavedBytes = 8;          // one register and the return address
    constexpr uint32_t kLocalBytes = 4;          // the active player's AI record

    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t team = ctx.team(load<int8_t>(ai + kAiSide));
    const auto clamp_store = [counter](int32_t value) {
        store<int8_t>(counter, static_cast<int8_t>(value < 0 ? 0 : value > kCounterMax ? kCounterMax : value));
    };

    if (TeamRecord(team).list_flag() == 0) {
        const uint32_t activePlayer = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActiveSlot)));
        const uint32_t activeAi = PlayerRecord(activePlayer).ai();
        store<uint32_t>(frame[0], activeAi);
        if (load<uint32_t>(ctx.world() + kWorldSide) != static_cast<uint32_t>(load<int8_t>(activeAi + kAiSide))) return;
        if (call_game<int32_t>(kFreeLane, activePlayer, kFarZones) != 1) return;
        clamp_store(load<int8_t>(counter) + 1);
        return;
    }

    if (load<int8_t>(team + kTeamOut) == 1) return;
    if (load<uint32_t>(ctx.state() + kStateTeamId) == static_cast<uint32_t>(load<int8_t>(team + kTeamId))) return;
    if (load<int8_t>(team + kTeamBlocked) != 0) return;
    const int8_t slot = load<int8_t>(ai + (load<int8_t>(team + kTeamSlotSource) == 0 ? kAiSlotA : kAiSlotB));
    const uint32_t player = load<uint32_t>(ai);
    const int8_t ballHalf =
        load<float>(ctx.world() + kWorldBallSide) > 0.0f ? load<int8_t>(team + kTeamHalfA) : load<int8_t>(team + kTeamHalfB);
    const uint32_t lane = ballHalf == 0 ? 2 : 0;
    if (load<int8_t>(team + kTeamLanes + lane) != slot) return;
    const int32_t line = lane == 2 ? 1 : 0;
    const float limit = load<float>(team + kTeamLines + 4 * line) * kLineScale;
    const int8_t side = PlayerRecord(player).z() > limit ? load<int8_t>(team + kTeamHalfA) : load<int8_t>(team + kTeamHalfB);
    if (side != line) return;
    clamp_store(load<int8_t>(counter) - 1);
}

// The heading the player's AI turns to this frame (0C0E3622), as a u16. `mode` 3 keeps the word +0x70; mode 1 steps
// half way towards the aim heading (at most 0x1FFF a frame when the record outranks the active player, else 0x2AAA);
// mode 2 does the same unless the player is the team's marked slot and its flags +0xB4 have no bit of 0x12, after
// asking the axis value and the free-lane test which zone mask (3, 6 or 12) applies: a free lane allows the turn at
// most 0x0FFF / 0x1555 a frame, no free lane keeps the heading. Other modes step at most 0x2AAA.
uint32_t ai_turn_heading(uint32_t player, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kAiRank = 0xB0;           // s8: rank of the record; 3 always outranks
    constexpr uint32_t kAiKeptHeading = 0x70;    // word returned in mode 3
    constexpr uint32_t kAiFlags = 0xB4;          // word: flag bits
    constexpr uint32_t kStateActiveSlot = 0x50;  // word in the match state: index of the active player
    constexpr uint32_t kTeamMarkedSlot = 0x278;  // word in the team record
    constexpr uint32_t kTeamLaneMode = 0x7F;     // s8 in the team record: 1 = lane lists by slot
    constexpr uint32_t kTeamLaneSource = 0x7C;   // s8 in the team record: 0 = look up through the slot map
    constexpr uint32_t kTeamSlotMap = 0x183;     // s8 table in the team record, indexed by (slot byte - 47)
    constexpr uint32_t kTeamSlotA = 0x17C;       // s8: slot byte of the single-lane case
    constexpr uint32_t kTeamSlotDirect = 0x9B;   // s8: the single lane's slot when not mapped
    constexpr uint32_t kTeamPairEnabled = 0x274; // s8: 0 = only the second slot counts, 1 = the second never does
    constexpr uint32_t kTeamPairBytes = 0x17B;   // two s8 slot bytes at +0 and +2, mapped through kTeamSlotMap
    constexpr uint32_t kTeamPairDirect = 0x9A;   // two s8 slots at +0 and +2 when not mapped
    constexpr int32_t kSlotMapBias = 47;
    constexpr int8_t kRankTop = 3;
    constexpr uint32_t kFlagsMarked = 0x12;
    constexpr uint32_t kStepStrong = 0x1FFF, kStepDefault = 0x2AAA;
    constexpr uint32_t kTurnStrong = 0x0FFF, kTurnWeak = 0x1555;
    constexpr int32_t kAxisFree = 3, kAxisLanes = 2;
    constexpr uint32_t kZonesNear = 3, kZonesMiddle = 6, kZonesFar = 12;  // zone masks for ai_point_is_free_lane
    constexpr uint32_t kSavedBytes = 28;   // six registers and the return address
    constexpr uint32_t kLocalBytes = 8;
    constexpr uint32_t kLocalSlotBytes = 0, kLocalTurn = 4;

    const PlayerRecord self(player);
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t team = ctx.team(self.side());
    const uint32_t ai = self.ai();
    const uint32_t heading = load<uint32_t>(ai + kAiHeading);
    const int8_t rank = load<int8_t>(ai + kAiRank);
    bool strong;
    if (rank == kRankTop) {
        strong = true;
    } else {
        const uint32_t activeAi =
            PlayerRecord(ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActiveSlot)))).ai();
        strong = rank > load<int8_t>(activeAi + kAiRank);
    }

    switch (mode) {
    case 3:
        return load<uint32_t>(ai + kAiKeptHeading) & 0xFFFF;
    case 1:
        return call_game<uint32_t>(kStepToward, heading, half_way_heading(ai, heading),
                                   strong ? kStepStrong : kStepDefault) &
               0xFFFF;
    case 2:
        break;
    default:
        return call_game<uint32_t>(kStepToward, heading, half_way_heading(ai, heading), kStepDefault) & 0xFFFF;
    }

    const int32_t slot = self.team_slot();
    const int32_t markedSlot = static_cast<int32_t>(load<uint32_t>(team + kTeamMarkedSlot));
    if (markedSlot == slot && (markedSlot != slot || (load<uint32_t>(ai + kAiFlags) & kFlagsMarked) == 0)) {
        return call_game<uint32_t>(kStepToward, heading, half_way_heading(ai, heading), kStepDefault) & 0xFFFF;
    }

    store<uint32_t>(frame[kLocalTurn], strong ? kTurnStrong : kTurnWeak);
    uint32_t zoneMask;
    const int8_t axis = static_cast<int8_t>(call_game<uint32_t>(kGetAxisValue, ai));
    if (axis == kAxisFree) {
        zoneMask = kZonesNear;
    } else if (axis != kAxisLanes) {
        zoneMask = kZonesFar;
    } else if (load<int8_t>(team + kTeamLaneMode) == 1) {
        int8_t laneSlot;
        if (load<int8_t>(team + kTeamLaneSource) == 0) {
            laneSlot = load<int8_t>(team + kTeamSlotMap + static_cast<uint32_t>(load<int8_t>(team + kTeamSlotA) -
                                                                                 kSlotMapBias));
        } else {
            laneSlot = load<int8_t>(team + kTeamSlotDirect);
        }
        zoneMask = self.team_slot() == laneSlot ? kZonesFar : kZonesMiddle;
    } else {
        const int8_t pairMode = load<int8_t>(team + kTeamPairEnabled);
        int32_t firstSlot, secondSlot;
        if (load<int8_t>(team + kTeamLaneSource) == 0) {
            const uint32_t pairBytes = team + kTeamPairBytes;
            store<uint32_t>(frame[kLocalSlotBytes], pairBytes);
            const uint32_t map = team + kTeamSlotMap;
            firstSlot = load<int8_t>(map + static_cast<uint32_t>(load<int8_t>(pairBytes) - kSlotMapBias));
            secondSlot = load<int8_t>(
                map + static_cast<uint32_t>(load<int8_t>(load<uint32_t>(frame[kLocalSlotBytes]) + 2) - kSlotMapBias));
        } else {
            const uint32_t pair = team + kTeamPairDirect;
            secondSlot = load<int8_t>(pair + 2);
            firstSlot = load<int8_t>(pair);
        }
        if (pairMode != 0 && firstSlot == slot) {
            zoneMask = kZonesFar;
        } else if (pairMode == 1) {
            zoneMask = kZonesMiddle;
        } else {
            zoneMask = secondSlot == slot ? kZonesFar : kZonesMiddle;
        }
    }

    if (call_game<int32_t>(kFreeLane, player, static_cast<int32_t>(static_cast<int8_t>(zoneMask))) == 0) {
        return heading & 0xFFFF;
    }
    return call_game<uint32_t>(kStepToward, heading, half_way_heading(ai, heading), load<uint32_t>(frame[kLocalTurn])) &
           0xFFFF;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C9A62, ai_step_zone_counter, game::player::ai_step_zone_counter)
VS2_GAME_FUNCTION(0x0C0E33BE, ai_point_is_free_lane, game::player::ai_point_is_free_lane)
VS2_GAME_FUNCTION(0x0C0E3622, ai_turn_heading, game::player::ai_turn_heading)
