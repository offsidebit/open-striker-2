// The team-mate scan of a player's ball AI record: the record's distance window (+176 near, +180 far) and value window
// (+188 near, +192 far) are first adjusted to the situation, then every team-mate in reach who faces back towards the
// player is handed to the candidate evaluator (0C0B4704), which keeps the best candidate so far in two frame words.
// What exactly the windows measure is not established; the names follow how the code pairs them.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "libc/runtime.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kDistanceBand = 0x0C1003FC;     // player_distance_band(team, distance) -> 0..3
constexpr uint32_t kIsPassive = 0x0C0B46E4;        // player_action_is_passive(code)
constexpr uint32_t kAngleInsideArc = 0x0C102404;   // player_angle_inside_arc(team, angle, z, arc)
constexpr uint32_t kEvaluate = 0x0C0B4704;         // (ai, player, mate, &bestValue, slope, distance, x, z), &best
constexpr uint32_t kCode13Update = 0x0C0B5750;     // (ai, player)
constexpr uint32_t kSpecialActionUpdate = 0x0C0B599A;  // (ai, player)

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;     // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryDistance = 0;    // float in the entry
constexpr uint32_t kEntryCode = 37;       // byte in the entry: the ball action code
constexpr uint32_t kAction = 136;         // word: pointer to the current action descriptor
constexpr uint32_t kAngle = 148;          // word / s16: the direction of the play
constexpr uint32_t kValueCount = 172;     // u8
constexpr uint32_t kNearDistance = 176, kFarDistance = 180;  // floats
constexpr uint32_t kRadius = 184;         // float: distance of the probe point along kAngle
constexpr uint32_t kNearValue = 188, kFarValue = 192;        // floats
constexpr uint32_t kWideWindow = 232;     // word: 1 = keep the wider value window

constexpr uint32_t kSpecialAction = 0x0C138244;  // the action descriptor with its own update
constexpr uint8_t kCode13 = 13;

// Team record.
constexpr uint32_t kFirstPlayer = 8, kLastPlayer = 44;  // words: player index range
constexpr uint32_t kTeamWord80 = 80;      // word compared as an angle
constexpr uint32_t kTeamAngle84 = 84, kTeamAngle92 = 92;  // s16 angles

// Player record and the AI record a player points to.
constexpr uint32_t kSlot = 12, kTeamIndex = 14;  // s8
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;
constexpr uint32_t kMateHeading = 132;    // s16 in a team-mate's AI record
constexpr uint32_t kMateDistance = 148;   // float in a team-mate's AI record

constexpr uint32_t kEventState = 10;      // byte of the event record (the context word +0x18)

// Magnitude of the 16-bit angle a - b.
uint32_t turn_between(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
}

uint32_t s16_at(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

void scale_field(uint32_t address, float factor) { store<float>(address, load<float>(address) * factor); }

}  // namespace

void ball_pass_scan(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;  // five registers, fr13..fr15, pr, MACL and four local words
    constexpr uint32_t kLocalBest = 0, kLocalBestValue = 4, kLocalX = 8, kLocalZ = 12;
    constexpr float kValueStep = 4.0f;
    const float kMinValue = float_from_bits(0x3C23D70A);       // 0.01
    constexpr float kCloseScale = 1.4f;                       // 0x3FB33333
    const float kPassiveScale = float_from_bits(0x3F999999);  // 1.2, one ulp below 1.2f
    const float kNarrowScale = float_from_bits(0x3ECCCCCC);   // 0.4, one ulp below 0.4f
    constexpr float kNearScale = 0.75f;
    constexpr float kWideZ = 24.0f, kArc = -22.5f, kWideNear = 2.0f;
    const float kReachMargin = float_from_bits(0x3F8CCCCC);   // 1.1, one ulp below 1.1f
    constexpr uint32_t kPassiveTurn = 12287, kAlignedTurn = 4095, kFacingTurn = 10922;
    constexpr uint32_t kHalfTurn = 0x8000;
    constexpr int32_t kNoBest = 32767;
    constexpr float kNoBestValue = 100.0f;

    // The original saves MACL around its own multiply (whose product its callees see) and its calls.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t entry = ai + multiply_u16(kEntrySize, load<uint8_t>(ai + kEntryIndex));
    const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));

    // Every value beyond the first narrows the value window by 4, down to 0.01.
    if (load<uint8_t>(ai + kValueCount) > 1) {
        const float step = static_cast<float>(static_cast<int32_t>(load<uint8_t>(ai + kValueCount) - 1u)) * kValueStep;
        store<float>(ai + kNearValue, load<float>(ai + kNearValue) - step);
        store<float>(ai + kFarValue, load<float>(ai + kFarValue) - step);
        if (kMinValue > load<float>(ai + kNearValue)) store<float>(ai + kNearValue, kMinValue);
        if (kMinValue > load<float>(ai + kFarValue)) store<float>(ai + kFarValue, kMinValue);
    }

    call_game<void>(kPolarOffset, load<uint32_t>(ai + kAngle), frame[kLocalX], frame[kLocalZ],
                    load<float>(player + kPositionX), load<float>(player + kPositionZ), load<float>(ai + kRadius));
    const float pointX = load<float>(frame[kLocalX]);
    const float pointZ = load<float>(frame[kLocalZ]);

    float scale = 0.0f;
    bool scaled = false;
    if (load<int8_t>(context_word(context, kCtxControlRecord) + kEventState) == 0 &&
        call_game<int32_t>(kDistanceBand, team, load<float>(entry + kEntryDistance)) == 3) {
        scale = kCloseScale;
        scaled = true;
    } else if (call_game<int32_t>(kIsPassive, static_cast<uint32_t>(load<uint8_t>(entry + kEntryCode))) == 1 &&
               turn_between(s16_at(ai + kAngle), s16_at(team + kTeamAngle92)) < kPassiveTurn) {
        scale = kPassiveScale;
        scaled = true;
    }

    if (scaled) {
        scale_field(ai + kFarValue, scale);
        scale_field(ai + kNearValue, scale);
        scale_field(ai + kNearDistance, kNearScale);
    } else if (load<int8_t>(entry + kEntryCode) == 0 &&
               !(turn_between(s16_at(ai + kAngle), load<uint32_t>(team + kTeamWord80)) >= kAlignedTurn &&
                 turn_between(s16_at(ai + kAngle), s16_at(team + kTeamAngle84)) >= kAlignedTurn)) {
        const float factor = load<uint32_t>(ai + kWideWindow) == 1 ? kNearScale : kNarrowScale;
        scale_field(ai + kFarValue, factor);
        scale_field(ai + kNearValue, factor);
    } else if (load<uint8_t>(entry + kEntryCode) == kCode13) {
        call_game<void>(kCode13Update, ai, player);
    } else if (load<uint32_t>(ai + kAction) == kSpecialAction) {
        call_game<void>(kSpecialActionUpdate, ai, player);
    }

    // Out wide and inside the team's arc, a close or middle distance band widens the near distance to 2.
    if (load<int8_t>(entry + kEntryCode) == 0 && std::fabs(load<float>(player + kPositionZ)) > kWideZ &&
        call_game<int32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kAngle), load<float>(player + kPositionZ),
                           kArc) != 0) {
        const uint8_t band =
            static_cast<uint8_t>(call_game<int32_t>(kDistanceBand, team, load<float>(entry + kEntryDistance)));
        if (band == 3 || band == 2) store<float>(ai + kNearDistance, kWideNear);
    }

    const float slope = (load<float>(ai + kFarValue) - load<float>(ai + kNearValue)) /
                        (load<float>(ai + kFarDistance) - load<float>(ai + kNearDistance));
    store<float>(frame[kLocalBestValue], kNoBestValue);
    store<int32_t>(frame[kLocalBest], kNoBest);
    for (int32_t index = load<int32_t>(team + kFirstPlayer); index <= load<int32_t>(team + kLastPlayer); ++index) {
        const uint32_t mate = ctx.player(index);
        const uint32_t mateAi = load<uint32_t>(mate + kAiRecord);
        if (load<int8_t>(mate + kSlot) == load<int8_t>(player + kSlot)) continue;
        const float mateDistance = load<float>(mateAi + kMateDistance);
        if (mateDistance > load<float>(ai + kFarDistance) * kReachMargin) continue;
        // The team-mate must face back along the play: his heading within 60 degrees of the reverse direction.
        if (turn_between(s16_at(mateAi + kMateHeading) + kHalfTurn, s16_at(ai + kAngle)) >= kFacingTurn) continue;
        const PushedWords best{frame[kLocalBest]};
        call_game<void>(kEvaluate, ai, player, mate, frame[kLocalBestValue], slope, load<float>(mateAi + kMateDistance),
                        pointX, pointZ);
    }
}


// The candidate evaluator of ball_pass_scan: rates team-mate `mate` as the receiver of a pass from `player`, whose
// ball AI record is `ai`; `distance` is the mate's AI distance, (x, z) the probe point, `slope` the value window's
// slope. The best candidate so far is kept in two words of the caller: its turn (stack argument) and its value.
//  * The lead weight (+212) is 0.6 for entry codes 0 and 10, 0 for 12, else 0.3; the lead scale (+208) is the action
//    descriptor's quadratic in the distance (+48, +52, +56).
//  * Mates in an animation of kind 1 or 26 (or holding a kind-1 animation in their AI) get no lead (scale below 5)
//    or a bonus of -5. Otherwise, with a weight above 0.1, kinds 2/13/14/30 on codes 0/10 lead 0.13 along the mate's
//    AI angle (+680) with weight 0.76 (bonus -6 for kinds 14/30); else the mate's step until its animation ends
//    gives a velocity lead (0.4 of the last step times the remaining time) and a bonus of minus 30 plus that time,
//    and - unless the scale with the bonus stays under 15 - a 0.13 lead along the quarter of the turn to the probe
//    point, weighted 0.8, 0.55 or 0.2 (along the AI angle) by how far the AI angle is from it. Action descriptors 2
//    and 3 of the profile table halve the weight.
//  * The lead target is the mate's position plus the velocity lead plus the weighted lead times the scale (bonus
//    added, at least 1). Its direction from the world reference must be within 135 degrees of the player's heading
//    when the record limits turns (+228). On the wing, outside the 20.1 band and in mode 3, the play angle (+148) is
//    nudged by 1601 or -1601 (player_angle_within_limit).
//  * With the point P at the mate's distance along the play angle from the world reference, the mate must be within
//    the lerped value of P (itself or its lead target), within the distance window (its distance or the reference's
//    distance to the target), and the target's turn from the play angle under a tolerance (33.75 degrees for code
//    12, else 45 minus a share of 22.5 by the distance off +196 on the matching side inside the arc, else 15 or
//    22.5). Records without the descriptor flag +92 keep the smallest turn; with it, the smallest value (the distance
//    off +196 plus the distance to P, plus a lerp of the turn to 20). The mate's number, the target and the distance
//    then go into the current entry.
void ball_pass_scan_evaluate_mate(uint32_t ai, uint32_t player, uint32_t mate, uint32_t bestValue, float slope,
                                  float distance, float x, float z, ContextPointer context) {
    constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;   // math_polar_offset16(angle, &a, &b, baseA, baseB, radius)
    constexpr uint32_t kClassifyAction = 0x0C0B1D92;  // ball_classify_action(side, angle) -> class
    constexpr uint32_t kAngleWithinLimit = 0x0C102502;  // player_angle_within_limit(team, angle, 4) -> u8
    constexpr uint32_t kLerpFrac16 = 0x0C10A02A;      // math_lerp_frac16(fraction, from, to) -> float
    constexpr uint32_t kProfileTable = 0x0C135AE4;    // action descriptors, 96 bytes each
    constexpr int32_t kProfileBytes = 96;
    constexpr uint32_t kFrameBytes = 124;  // r8-r13, fr12-fr15, pr, MACL and 76 bytes of locals
    constexpr uint32_t kLocalLeadZ = 0, kLocalLeadX = 4;      // the weighted lead's direction (cos, sin parts)
    constexpr uint32_t kLocalPointX = 16, kLocalPointZ = 20;  // P

    // Ball AI record, its entries and its action descriptor.
    constexpr uint32_t kEntryX = 0, kEntryZ = 4, kEntryDistanceOut = 8, kEntryPlayer = 39;
    constexpr uint32_t kLeadScale = 208, kLeadWeight = 212;  // floats
    constexpr uint32_t kArcAngle = 224;     // word
    constexpr uint32_t kLimitTurns = 228;   // word
    constexpr uint32_t kIdealDistance = 196;  // float
    constexpr uint32_t kActionSquare = 48, kActionLinear = 52, kActionConstant = 56;  // floats
    constexpr uint32_t kActionKeepsValue = 92;  // s8
    // Team-mate, its AI record and its animation records.
    constexpr uint32_t kAnim = 68;          // s16: animation id
    constexpr uint32_t kPreviousX = 1148, kPreviousZ = 1156;
    constexpr uint32_t kAnimTime = 1184;    // float
    constexpr uint32_t kMateAngle = 680;    // word
    constexpr uint32_t kMateHoldsAnim = 836;  // u8
    constexpr uint32_t kMateHeldAnim = 838;   // u16: animation id
    constexpr uint32_t kCtxAnimRecords = 56;  // pointer: animation record per animation id
    constexpr uint32_t kAnimKind = 17;      // u8
    constexpr uint32_t kAnimLength = 96;    // float
    // Passer, its AI record, its team and the world.
    constexpr uint32_t kHeading = 44;       // word
    constexpr uint32_t kPasserReady = 17;   // s8 in the passer's AI record
    constexpr uint32_t kPasserRole = 176;   // s8 in the passer's AI record: roles 2 and 3 may nudge the angle
    constexpr uint32_t kSidePositive = 58, kSideNegative = 59, kModeAhead = 60, kModeBehind = 61;  // s8
    constexpr uint32_t kLaneWidths = 64, kDirection = 72, kGoalLine = 76, kTeamDepth = 836;  // floats
    constexpr uint32_t kWorldReference = 14488;  // pointer: record with x +8, z +16

    const float kLeadNear = 0x1.333332p-1f;       // 0.6 (0x3F199999)
    const float kLeadFar = 0x1.333332p-2f;        // 0.3 (0x3E999999)
    const float kLeadMinimum = 0x1.999998p-4f;    // 0.1 (0x3DCCCCCC)
    const float kLeadStep = 0x1.0ac082p-3f;       // 0.13025 (0x3E056041)
    constexpr float kLeadAimed = 0.76f;           // 0x3F428F5C
    const float kVelocityShare = 0x1.999998p-2f;  // 0.4 (0x3ECCCCCC)
    const float kLeadAligned = 0x1.999998p-1f;    // 0.8 (0x3F4CCCCC)
    const float kLeadOblique = 0x1.199998p-1f;    // 0.55 (0x3F0CCCCC)
    const float kLeadAcross = 0x1.999998p-3f;     // 0.2 (0x3E4CCCCC)
    const float kWingBand = 0x1.419998p+4f;       // 20.1 (0x41A0CCCC)
    const float kDegree = 0x1.6c16c0p+7f;         // 182.044434 (0x43360B60): binary angle units per degree
    constexpr float kArc = -22.5f, kGoalLineScale = 26.25f, kDepthScale = 5.0f;
    constexpr uint32_t kQuarter = 16384, kHalf = 32768, kThreeQuarters = 49152;
    constexpr uint32_t kAlignedTurn = 8191, kObliqueTurn = 16383, kLimitTurn = 24575, kFacingTurn = 4095;
    constexpr uint32_t kNudge = 1601, kNudgeBack = 63935;
    constexpr uint32_t kMinusHalf = 0xFFFF8001;  // -32767

    const uint32_t bestTurn = stack_argument<uint32_t>(0);
    const SavedCalleeSavedFloats savedFloats;
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const auto lead = [&](uint32_t part) { return load<float>(frame[part]); };
    const auto clearLead = [&] {
        store<float>(frame[kLocalLeadZ], 0.0f);
        store<float>(frame[kLocalLeadX], 0.0f);
    };
    const auto modeAt = [](uint32_t team, float value, float line) {
        return load<int8_t>(team + (value > line ? kModeAhead : kModeBehind));
    };
    const auto angleTo = [&](float dx, float dz) {
        return static_cast<int16_t>(context_angle(context.address, dx, dz));
    };

    const uint32_t entry = ai + multiply_u16(kEntrySize, load<uint8_t>(ai + kEntryIndex));
    const uint32_t animRecords = load<uint32_t>(context.address + kCtxAnimRecords);
    const uint32_t mateAnim = load<uint32_t>(animRecords + 4 * load<int16_t>(mate + kAnim));
    const uint32_t mateAi = load<uint32_t>(mate + kAiRecord);
    float bonus = 0.0f;
    clearLead();
    const uint8_t kind = load<uint8_t>(mateAnim + kAnimKind);
    const uint8_t code = load<uint8_t>(entry + kEntryCode);
    float velocityX = 0.0f, velocityZ = 0.0f;

    bool scaleWeight = true;
    if (code == 12) {
        store<float>(ai + kLeadWeight, 0.0f);
        scaleWeight = false;
    } else {
        store<float>(ai + kLeadWeight, code == 0 || code == 10 ? kLeadNear : kLeadFar);
        const uint32_t mateAngle = load<uint32_t>(mateAi + kMateAngle);
        const uint32_t action = load<uint32_t>(ai + kAction);
        const float square = load<float>(action + kActionSquare) * distance;
        const float linear = load<float>(action + kActionLinear) * distance;
        store<float>(ai + kLeadScale, distance * square + linear + load<float>(action + kActionConstant));

        const bool still = kind == 1 || kind == 26 ||
                           (load<uint8_t>(mateAi + kMateHoldsAnim) == 1 &&
                            load<uint8_t>(load<uint32_t>(load<uint32_t>(context.address + kCtxAnimRecords) +
                                                         4 * load<uint16_t>(mateAi + kMateHeldAnim)) +
                                          kAnimKind) == 1);
        if (still) {
            if (5.0f > load<float>(ai + kLeadScale)) {
                clearLead();
                store<float>(ai + kLeadWeight, 0.0f);
                scaleWeight = false;
            } else {
                bonus = -5.0f;
            }
        } else if (load<float>(ai + kLeadWeight) > kLeadMinimum &&
                   (kind == 2 || kind == 14 || kind == 13 || kind == 30) && (code == 0 || code == 10)) {
            call_game(kPolarOffset16, mateAngle, frame[kLocalLeadX], frame[kLocalLeadZ], 0.0f, 0.0f, kLeadStep);
            store<float>(ai + kLeadWeight, kLeadAimed);
            if (kind == 14 || kind == 30) bonus = -6.0f;
        } else {
            const float remaining = load<float>(mateAnim + kAnimLength) - load<float>(mate + kAnimTime);
            bonus = bonus - (remaining + 30.0f);
            velocityX = (load<float>(mate + kPositionX) - load<float>(mate + kPreviousX)) * remaining * kVelocityShare;
            velocityZ = (load<float>(mate + kPositionZ) - load<float>(mate + kPreviousZ)) * remaining * kVelocityShare;
            if (15.0f > load<float>(ai + kLeadScale) + bonus) {
                clearLead();
                store<float>(ai + kLeadWeight, 0.0f);
            } else {
                const uint32_t towards = static_cast<uint16_t>(
                    angleTo(x - load<float>(mate + kPositionX), z - load<float>(mate + kPositionZ)));
                uint32_t quarter = towards;
                if (towards >= kHalf) {
                    if (towards > kHalf) quarter = kThreeQuarters;
                } else if (towards != 0) {
                    quarter = kQuarter;
                }
                const uint32_t gap = turn_between(mateAngle, quarter);
                if (gap < kAlignedTurn) {
                    store<float>(ai + kLeadWeight, kLeadAligned);
                } else if (gap >= kObliqueTurn) {
                    store<float>(ai + kLeadWeight, kLeadAcross);
                    quarter = mateAngle;
                } else {
                    store<float>(ai + kLeadWeight, kLeadOblique);
                }
                call_game(kPolarOffset16, quarter & 0xFFFF, frame[kLocalLeadX], frame[kLocalLeadZ], 0.0f, 0.0f,
                          kLeadStep);
            }
        }
    }
    if (scaleWeight) {
        const int32_t profile =
            game_div(static_cast<int32_t>(load<uint32_t>(ai + kAction) - kProfileTable), kProfileBytes);
        if (profile == 2 || profile == 3) store<float>(ai + kLeadWeight, load<float>(ai + kLeadWeight) * 0.5f);
    }

    store<float>(ai + kLeadScale, load<float>(ai + kLeadScale) + bonus);
    if (1.0f > load<float>(ai + kLeadScale)) store<float>(ai + kLeadScale, 1.0f);
    const float scale = load<float>(ai + kLeadScale);
    const float weight = load<float>(ai + kLeadWeight);
    const float targetX = velocityX + (weight * (lead(kLocalLeadX) * scale) + load<float>(mate + kPositionX));
    const float targetZ = velocityZ + (weight * (lead(kLocalLeadZ) * scale) + load<float>(mate + kPositionZ));

    const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
    const uint32_t targetAngle = static_cast<uint16_t>(
        angleTo(targetX - load<float>(reference + 8), targetZ - load<float>(reference + 16)));
    const int16_t turn = static_cast<int16_t>(targetAngle - load<int16_t>(ai + kAngle));
    if (load<uint32_t>(ai + kLimitTurns) != 0 &&
        turn_between(targetAngle, load<uint32_t>(player + kHeading)) > kLimitTurn) {
        return;
    }

    const int32_t teamIndex = load<int8_t>(player + kTeamIndex);
    const uint32_t team = ctx.team(teamIndex);
    const bool passerPositive = load<float>(player + kPositionZ) > 0.0f;
    const uint8_t sideFlag =
        static_cast<uint8_t>(load<int8_t>(team + (passerPositive ? kSidePositive : kSideNegative)));
    const uint32_t passerAi = load<uint32_t>(player + kAiRecord);
    const uint8_t role = static_cast<uint8_t>(load<int8_t>(passerAi + kPasserRole));
    if (load<int8_t>(passerAi + kPasserReady) != 0 && load<int8_t>(entry + kEntryCode) == 0 &&
        (role == 3 || role == 2) &&
        static_cast<uint8_t>(call_game<int32_t>(kClassifyAction, teamIndex, load<uint32_t>(ai + kAngle))) == 1 &&
        kWingBand > std::fabs(load<float>(player + kPositionZ)) &&
        call_game<int32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kArcAngle), load<float>(player + kPositionZ),
                           kArc) != 0 &&
        modeAt(team, load<float>(player + kPositionX), load<float>(team + kGoalLine) * kGoalLineScale) == 3 &&
        modeAt(team, load<float>(team + kTeamDepth), load<float>(team + kDirection) * kDepthScale) == 3) {
        const uint32_t nudge =
            static_cast<uint8_t>(call_game<int32_t>(kAngleWithinLimit, team, load<uint32_t>(ai + kAngle), 4)) == 0
                ? kNudge
                : kNudgeBack;
        store<uint32_t>(ai + kAngle, (load<int16_t>(ai + kAngle) + nudge) & 0xFFFF);
    }

    const uint32_t from = load<uint32_t>(ctx.world() + kWorldReference);
    call_game(kPolarOffset16, load<uint32_t>(ai + kAngle), frame[kLocalPointX], frame[kLocalPointZ],
              load<float>(from + 8), load<float>(from + 16), distance);
    const float limit = (distance - load<float>(ai + kNearDistance)) * slope + load<float>(ai + kNearValue);
    const float pointX = load<float>(frame[kLocalPointX]), pointZ = load<float>(frame[kLocalPointZ]);
    const float pointToTarget = planar_distance(pointX - targetX, pointZ - targetZ);
    const float pointToMate =
        planar_distance(pointX - load<float>(mate + kPositionX), pointZ - load<float>(mate + kPositionZ));
    const uint32_t again = load<uint32_t>(ctx.world() + kWorldReference);
    const float referenceToTarget =
        planar_distance(load<float>(again + 8) - targetX, load<float>(again + 16) - targetZ);
    if (pointToMate > limit && pointToTarget > limit) return;
    if (!(distance > load<float>(ai + kNearDistance)) && !(referenceToTarget > load<float>(ai + kNearDistance))) return;
    if (!(load<float>(ai + kFarDistance) > distance) && !(load<float>(ai + kFarDistance) > referenceToTarget)) return;

    const float offIdeal = distance - load<float>(ai + kIdealDistance);
    float toleranceDegrees;
    if (load<uint8_t>(entry + kEntryCode) == 12) {
        toleranceDegrees = 33.75f;
    } else {
        const float laneLine = load<float>(team + kLaneWidths + 4 * sideFlag) * kWingBand;
        const int8_t mateSide = load<int8_t>(team + (load<float>(mate + kPositionZ) > laneLine ? kSidePositive
                                                                                                : kSideNegative));
        if (mateSide == sideFlag && call_game<int32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kAngle),
                                                       load<float>(player + kPositionZ), kArc) != 0) {
            const float edge = offIdeal > 0.0f ? load<float>(ai + kFarDistance) : load<float>(ai + kNearDistance);
            const float span = std::fabs(load<float>(ai + kIdealDistance) - edge);
            const float share = span == 0.0f ? 0.0f : std::fabs(offIdeal) / span * 22.5f;
            toleranceDegrees = 45.0f - share;
        } else if (turn_between(s16_at(ai + kAngle), 0) >= kFacingTurn &&
                   turn_between(s16_at(ai + kAngle) + kMinusHalf, 0) >= kFacingTurn) {
            toleranceDegrees = 22.5f;
        } else {
            toleranceDegrees = 15.0f;
        }
    }
    const uint32_t turnSize = turn_between(static_cast<uint32_t>(turn), 0);
    if (static_cast<int32_t>(turnSize) >= static_cast<int32_t>(op_ftrc(toleranceDegrees * kDegree))) return;

    if (load<int8_t>(load<uint32_t>(ai + kAction) + kActionKeepsValue) == 0) {
        const int32_t best = load<int32_t>(bestTurn);
        const uint32_t bestSize = (best >= 0 ? static_cast<uint32_t>(best) : 0u - static_cast<uint32_t>(best)) & 0xFFFF;
        if (turnSize >= bestSize) return;
        store<int32_t>(bestTurn, turn);
        store<float>(bestValue, distance);
    } else {
        const float turnValue = call_game<float>(kLerpFrac16, static_cast<int32_t>(turn), 0.0f, 20.0f);
        const float viaMate = std::fabs(offIdeal) + pointToMate + turnValue;
        const float viaTarget = std::fabs(offIdeal) + pointToTarget + turnValue;
        const float best = load<float>(bestValue);
        if (!(best > viaMate) && !(best > viaTarget)) return;
        store<int32_t>(bestTurn, turn);
        store<float>(bestValue, viaTarget);
    }
    store<uint8_t>(entry + kEntryPlayer, static_cast<uint8_t>(load<int8_t>(mate + kSlot)));
    store<float>(entry + kEntryX, targetX);
    store<float>(entry + kEntryZ, targetZ);
    store<float>(entry + kEntryDistanceOut, distance);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B436E, ball_pass_scan, game::player::ball_pass_scan)
VS2_GAME_FUNCTION(0x0C0B4704, ball_pass_scan_evaluate_mate, game::player::ball_pass_scan_evaluate_mate)
