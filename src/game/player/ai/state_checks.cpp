// AI step checks on a player's action stage (byte +3) and phase (byte +0): each decides whether the current AI step
// may go on and, for the gating checks, resets the step when it may not. Angles are 16-bit binary angles (65536 per
// turn); headings are rounded to the nearest eighth of a turn before they are compared.
//
// Arguments: `player` is the AI step record of a player, `other` the player record it belongs to (its +0xD00 word is
// the team record). The context (r14) holds per-slot tables.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepPhase = 0x00;      // byte: phase, 3 and 4 are the late phases
constexpr uint32_t kStepMode = 0x01;       // byte: 0..2, selects how the heading is nudged
constexpr uint32_t kStepTimer = 0x02;      // byte: set to -2 when the step is reset
constexpr uint32_t kStepStage = 0x03;      // byte: action stage
constexpr uint32_t kStepHeadingFrom = 12;  // word: heading at the start (low 16 bits)
constexpr uint32_t kStepHeadingTo = 16;    // word: heading aimed at (low 16 bits)
constexpr uint32_t kStepHeading = 28;      // word: current heading (signed)
constexpr uint32_t kStepSubFlag = 33;      // byte: cleared with the word at +36 when stage 2 ends
constexpr uint32_t kStepSubWord = 36;      // word

// Player record.
constexpr uint32_t kPlayerTeam = 0xD00;    // word: team record (3328)
constexpr uint32_t kPlayerSide = 12;       // signed byte: side, compared with the context's active side
constexpr uint32_t kPlayerSlot = 14;       // signed byte: slot index into the context's slot records
constexpr uint32_t kPlayerTeamSlot = 15;   // signed byte: slot index used to find the opposing record
constexpr uint32_t kPlayerX = 1136;        // float: x position
constexpr uint32_t kPlayerZ = 1144;        // float: z position

// Team record.
constexpr uint32_t kTeamCategoryKey = 628;  // sub-record handed to the classifier; its word is an entity pointer
constexpr uint32_t kTeamSecondEntity = 632; // word: second entity pointer, used when kTeamHasSecond is 1
constexpr uint32_t kTeamHasSecond = 836;    // byte
constexpr uint32_t kTeamModeByte = 178;     // signed byte: 0 or 1 allow the band check

// Entity record (pointed to by the team's words at 628 / 632).
constexpr uint32_t kEntityKind = 16;        // byte: 3 is special
constexpr uint32_t kEntityType = 17;        // byte: 17 is special

// Context (r14).
constexpr uint32_t kContextWorld = 4;        // word: world record
constexpr uint32_t kContextActive = 8;       // word: record whose word at +60 is the active side
constexpr uint32_t kContextFlags = 20;       // word: record whose word at +164 blocks the checks when non-zero
constexpr uint32_t kContextSlots = 76;       // words: slot records indexed by a player's slot byte
constexpr uint32_t kContextPlayers = 196;    // words: player records indexed by a slot record's index
constexpr uint32_t kWorldMatchFlag = 14680;  // signed byte of the world record: 1 stops the late-phase checks
constexpr uint32_t kActiveSide = 60;
constexpr uint32_t kFlagsBlock = 164;
constexpr uint32_t kSlotKindForward = 60;    // byte of a slot record: kind while moving towards +x
constexpr uint32_t kSlotKindBackward = 61;   // byte of a slot record: kind otherwise
constexpr uint32_t kSlotIndex = 776;         // word of a slot record: index into kContextPlayers

constexpr uint32_t kClassify = 0x0C05D1B2;     // ai_classify_by_type(sub-record, player): category in the low byte
constexpr uint32_t kMotionFlag = 0x0C07EB04;   // player_check_motion_flag(player)
constexpr uint32_t kAngleBiased = 0x0C0E4EEC;  // player_get_angle16_biased(record)
constexpr uint32_t kBandCheck = 0x0C07F390;    // ai_check_wide_option(step, player)
constexpr uint32_t kTurningFast = 0x0C0E50C4;  // player_is_turning_fast(player): low byte 1 when fast

constexpr int32_t kHalfTurn = 32767;      // heading of the +z direction is 32767, of the -z direction 0
constexpr int8_t kResetTimer = -2;

// Rounds a heading to the nearest multiple of 8192 (an eighth of a turn), halves away from zero.
uint32_t round_to_octant(int32_t heading) {
    constexpr int32_t kHalfOctant = 4096;
    constexpr uint32_t kOctantMask = 0xFFFFE000u;
    const uint32_t bias = static_cast<uint32_t>(heading >= 0 ? kHalfOctant : -kHalfOctant);
    return (bias + static_cast<uint32_t>(heading)) & kOctantMask;
}

// Magnitude of a 16-bit signed angle difference, as the original takes it (negate when negative).
int32_t angle_magnitude(uint32_t difference) {
    const int32_t value = static_cast<int16_t>(difference);
    return value >= 0 ? value : -value;
}

// The player record of the opposing slot: context slot record of the player's +15 byte, its index, the context's
// record for that index and the record that one points to.
uint32_t opposing_record(uint32_t player, uint32_t context) {
    const int32_t slot = load<int8_t>(player + kPlayerTeamSlot);
    const uint32_t slotRecord = load<uint32_t>(context + kContextSlots + 4 * slot);
    const uint32_t index = load<uint32_t>(slotRecord + kSlotIndex);
    const uint32_t record = load<uint32_t>(context + kContextPlayers + 4 * index);
    return load<uint32_t>(record + kPlayerTeam);
}

// The z-direction heading the player moves in: 32767 when its z is positive, else 0.
uint32_t z_heading(uint32_t player) {
    return load<float>(player + kPlayerZ) > 0.0f ? kHalfTurn : 0;
}

bool entity_kind_is(uint32_t team, uint32_t pointerOffset, uint32_t field, uint8_t value) {
    return load<uint8_t>(load<uint32_t>(team + pointerOffset) + field) == value;
}

void reset_step(uint32_t step) {
    store<uint8_t>(step + kStepPhase, 0);
    store<uint8_t>(step + kStepStage, 0);
    store<int8_t>(step + kStepTimer, kResetTimer);
}

}  // namespace

// ai_stage_three_gate: stage-3 gate. Passes when the team's first entity classifies as 1 or is of type 17 / kind 3, or,
// with a second entity, when that one is of type 17 / kind 3. Blocked by the context flag. Resets the step on failure.
int32_t stage_three_gate(uint32_t step, uint32_t player, ContextPointer context) {
    bool passed = false;
    if (load<uint8_t>(step + kStepStage) == 3 &&
        load<uint32_t>(load<uint32_t>(context.address + kContextFlags) + kFlagsBlock) == 0) {
        const uint32_t team = load<uint32_t>(player + kPlayerTeam);
        GuestFrame frame(20);  // four saved registers and the return address
        if ((call_game<uint32_t>(kClassify, team + kTeamCategoryKey, player) & 0xFF) == 1 ||
            entity_kind_is(team, kTeamCategoryKey, kEntityType, 17) ||
            entity_kind_is(team, kTeamCategoryKey, kEntityKind, 3)) {
            passed = true;
        } else if (load<uint8_t>(team + kTeamHasSecond) == 1) {
            passed = entity_kind_is(team, kTeamSecondEntity, kEntityType, 17) ||
                     entity_kind_is(team, kTeamSecondEntity, kEntityKind, 3);
        }
    }
    if (!passed) reset_step(step);
    return passed ? 1 : 0;
}

// ai_stage_two_gate: stage-2 gate. While the sub-flag is clear and the slot kind (for the player's direction) is 2, the
// band check (allowed by team mode byte 0 or 1) passes the step outright. Otherwise the step goes on when the player
// is on the active side or the team's entities are of kind 3; else the step and its sub-state are reset.
int32_t stage_two_gate(uint32_t step, uint32_t player, ContextPointer context) {
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    if (load<uint8_t>(step + kStepStage) != 2) {
        store<uint8_t>(step + kStepSubFlag, 0);
        store<uint32_t>(step + kStepSubWord, 0);
        return 0;
    }
    GuestFrame frame(24);  // five saved registers and the return address
    if (load<int8_t>(step + kStepSubFlag) == 0) {
        const int32_t slot = load<int8_t>(player + kPlayerSlot);
        const uint32_t slotRecord = load<uint32_t>(context.address + kContextSlots + 4 * slot);
        const int8_t kind = load<float>(player + kPlayerX) > 0.0f ? load<int8_t>(slotRecord + kSlotKindForward)
                                                                  : load<int8_t>(slotRecord + kSlotKindBackward);
        if (kind == 2) {
            const bool modeAllows = load<int8_t>(team + kTeamModeByte) == 0 || load<int8_t>(team + kTeamModeByte) == 1;
            if (modeAllows && call_game<int32_t>(kBandCheck, step, player) != 0) return 1;
        }
    }
    bool passed = false;
    if (load<uint32_t>(load<uint32_t>(context.address + kContextFlags) + kFlagsBlock) == 0) {
        const uint32_t activeSide = load<uint32_t>(load<uint32_t>(context.address + kContextActive) + kActiveSide);
        if (activeSide == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))) ||
            entity_kind_is(team, kTeamCategoryKey, kEntityKind, 3)) {
            passed = true;
        } else if (load<uint8_t>(team + kTeamHasSecond) == 1) {
            passed = entity_kind_is(team, kTeamSecondEntity, kEntityKind, 3);
        }
    }
    if (!passed) {
        reset_step(step);
        store<uint8_t>(step + kStepSubFlag, 0);
        store<uint32_t>(step + kStepSubWord, 0);
    }
    return passed ? 1 : 0;
}

// ai_late_phase_heading_check: late-phase heading check in stage 2. Passes when the player's motion flag is set and its heading,
// rounded to an eighth of a turn, lies within 12287 units of its z direction. Does not reset anything.
int32_t late_phase_heading_check(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr int32_t kTolerance = 12287;
    if (load<uint8_t>(step + kStepStage) != 2) return 0;
    const uint8_t phase = load<uint8_t>(step + kStepPhase);
    if (phase != 3 && phase != 4) return 0;
    if (load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMatchFlag) == 1) return 0;
    {
        GuestFrame frame(12);  // two saved registers, the return address, one local word
        store<uint32_t>(frame[0], player);
        if (call_game<int32_t>(kMotionFlag, player) == 0) return 0;
    }
    const uint32_t direction = z_heading(player);
    const int32_t heading = load<int32_t>(step + kStepHeading);
    const int32_t difference = angle_magnitude(round_to_octant(heading) - direction);
    return static_cast<uint16_t>(difference) > kTolerance ? 0 : 1;
}

// ai_heading_direction_check: direction check. Fails when the team's first entity classifies as 1; otherwise passes when the
// rounded heading is within 20479 units of the step's target heading and within 12287 units of the z direction.
int32_t heading_direction_check(uint32_t step, uint32_t player) {
    constexpr int32_t kTargetTolerance = 20479;
    constexpr int32_t kDirectionTolerance = 12287;
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    {
        GuestFrame frame(16);  // two saved registers, the return address, two local words
        store<uint32_t>(frame[0], step);
        store<uint32_t>(frame[4], team);
        if ((call_game<uint32_t>(kClassify, team + kTeamCategoryKey, player) & 0xFF) == 1) return 0;
    }
    const uint32_t rounded = round_to_octant(load<int32_t>(step + kStepHeading));
    const int32_t toTarget = angle_magnitude(rounded - load<uint32_t>(step + kStepHeadingTo));
    if (static_cast<uint16_t>(toTarget) >= kTargetTolerance) return 0;
    const int32_t toDirection = angle_magnitude(rounded - z_heading(player));
    return static_cast<uint16_t>(toDirection) > kDirectionTolerance ? 0 : 1;
}

// ai_pick_side_heading: picks one of two diagonal headings for a sideways move and returns it. Which pair depends on whether
// the player turns far (more than 20479 units between the step's headings, or |x| beyond 47.5) and on the sign of x;
// the z sign picks the candidates; the one farther from the opposing record's heading wins (ties to the first).
int32_t pick_side_heading(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr int32_t kFarTurn = 20479;
    constexpr float kFarX = 47.5f;  // (0x423E0000)
    const int32_t turn =
        angle_magnitude(load<uint32_t>(step + kStepHeadingTo) - load<uint32_t>(step + kStepHeadingFrom));
    bool towardsLow;
    if (turn > kFarTurn || std::fabs(load<float>(player + kPlayerX)) > kFarX) {
        towardsLow = !(load<float>(player + kPlayerX) > 0.0f);
    } else {
        towardsLow = load<float>(player + kPlayerX) > 0.0f;
    }

    uint32_t first, second;
    if (!towardsLow) {
        first = 49151;
        second = load<float>(player + kPlayerZ) > 0.0f ? 40959 : 57343;
    } else {
        first = 16383;
        second = load<float>(player + kPlayerZ) > 0.0f ? 24575 : 8191;
    }
    const uint32_t opposing = opposing_record(player, context.address);
    GuestFrame frame(20);  // four saved registers and the return address
    const int32_t fromFirst = static_cast<int16_t>(call_game<uint32_t>(kAngleBiased, opposing) - first);
    const int32_t fromSecond = static_cast<int16_t>(call_game<uint32_t>(kAngleBiased, opposing) - second);
    const int32_t magnitudeFirst = fromFirst >= 0 ? fromFirst : -fromFirst;
    const int32_t magnitudeSecond = fromSecond >= 0 ? fromSecond : -fromSecond;
    return static_cast<int32_t>(magnitudeFirst >= magnitudeSecond ? first : second);
}

// ai_late_phase_fast_check: late-phase check in stage 2 for a fast player: |z| beyond 9.1, motion flag not 1 and the step's
// heading within 4095 units of the z direction.
int32_t late_phase_fast_check(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr float kFastZ = 0x1.233332p+3f;  // game value 9.09999943 (0x41119999)
    constexpr int32_t kTolerance = 4095;
    if (load<uint8_t>(step + kStepStage) != 2) return 0;
    const uint8_t phase = load<uint8_t>(step + kStepPhase);
    if (phase != 3 && phase != 4) return 0;
    if (load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMatchFlag) == 1) return 0;
    if (!(std::fabs(load<float>(player + kPlayerZ)) > kFastZ)) return 0;
    {
        GuestFrame frame(12);  // two saved registers and the return address
        if (call_game<int32_t>(kMotionFlag, player) == 1) return 0;
    }
    const uint32_t direction = z_heading(player);
    const int32_t difference = angle_magnitude(load<uint32_t>(step + kStepHeading) - direction);
    return static_cast<uint16_t>(difference) >= kTolerance ? 0 : 1;
}

// ai_nudged_step_heading: heading for the step, the step's heading rounded to an eighth of a turn and nudged by 8191 units
// relative to the opposing record's heading. Mode 0/1 nudges towards it, mode 3+ away from it, mode 2 never nudges;
// no nudge when the difference exceeds 16383. Returns the low 16 bits.
int32_t nudged_step_heading(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr int32_t kNudgeLimit = 16383;
    constexpr uint32_t kNudge = 8191;
    const uint32_t opposing = opposing_record(player, context.address);
    const uint32_t rounded = round_to_octant(load<int32_t>(step + kStepHeading));
    uint32_t angle;
    {
        GuestFrame frame(12);  // two saved registers and the return address
        angle = call_game<uint32_t>(kAngleBiased, opposing);
    }
    const int32_t difference = static_cast<int16_t>(angle - rounded);
    const int32_t magnitude = difference >= 0 ? difference : -difference;
    const int32_t mode = load<uint8_t>(step + kStepMode);
    uint32_t heading;
    if (mode > 1) {
        if (!(mode > 2) || magnitude > kNudgeLimit) {
            heading = rounded;
        } else {
            heading = rounded + (difference > 0 ? -kNudge : kNudge);
        }
    } else if (magnitude > kNudgeLimit) {
        heading = rounded;
    } else {
        heading = rounded + (difference > 0 ? kNudge : -kNudge);
    }
    return static_cast<int32_t>(heading & 0xFFFF);
}

// ai_choose_turn_headings: writes a pair of candidate headings for a turn to `out` (+0 primary, +4 secondary). A turn of 12287
// units or more away from the reversed start heading keeps the start heading; one under 4095 picks fixed diagonals
// by the turn's sign and the player's slot; in between both are offsets from the target heading, chosen by the slot
// and whether the player turns fast. A primary within 4095 units of the diagonal for the player's z side falls back
// to the start heading.
void choose_turn_headings(uint32_t step, uint32_t player, uint32_t out) {
    constexpr uint32_t kHalfTurnOffset = 32768;
    constexpr int32_t kWideTurn = 12287;
    constexpr int32_t kNarrowTurn = 4095;
    constexpr float kForwardZ = 0x1.d47ae0p+1f;  // game value 3.65999985 (0x406A3D70)
    auto first_slot = [&] { return load<int8_t>(player + kPlayerSlot) == 0; };
    const uint32_t reversed = (load<uint32_t>(step + kStepHeadingFrom) + kHalfTurnOffset) & 0xFFFF;
    const int32_t turn = static_cast<int16_t>(load<uint32_t>(step + kStepHeadingTo) - reversed);
    const int32_t magnitude = turn >= 0 ? turn : -turn;
    if (magnitude >= kWideTurn) {
        const uint32_t start = load<uint32_t>(step + kStepHeadingFrom);
        store<uint32_t>(out + 4, start);
        store<uint32_t>(out + 0, start);
    } else if (!(magnitude >= kNarrowTurn)) {
        if (turn > 0) {
            store<uint32_t>(out + 0, first_slot() ? 24575 : 57343);
            store<uint32_t>(out + 4, first_slot() ? 32767 : 0);
        } else {
            store<uint32_t>(out + 0, first_slot() ? 8191 : 40959);
            store<uint32_t>(out + 4, first_slot() ? 0 : 32767);
        }
    } else {
        bool high;
        {
            GuestFrame frame(16);  // three saved registers and the return address
            const int8_t fast = static_cast<int8_t>(call_game<uint32_t>(kTurningFast, player));
            high = fast == 1 ? first_slot() : !first_slot();
        }
        const uint32_t target = load<uint32_t>(step + kStepHeadingTo);
        if (high) {
            store<uint32_t>(out + 0, (target + 40961) & 0xFFFF);
            store<uint32_t>(out + 4, (load<uint32_t>(step + kStepHeadingTo) + 49153) & 0xFFFF);
        } else {
            store<uint32_t>(out + 0, (target + 24575) & 0xFFFF);
            store<uint32_t>(out + 4, (load<uint32_t>(step + kStepHeadingTo) + 16383) & 0xFFFF);
        }
    }

    uint32_t diagonal;
    if (load<float>(player + kPlayerZ) > kForwardZ) {
        diagonal = first_slot() ? 24575 : 40959;
    } else {
        diagonal = first_slot() ? 8191 : 57343;
    }
    if (angle_magnitude(diagonal - load<uint32_t>(out + 0)) < kNarrowTurn) {
        store<uint32_t>(out + 0, load<uint32_t>(step + kStepHeadingFrom) & 0xFFFF);
    }
}

namespace {

constexpr uint32_t kRandomAbs = 0x0C10AA1C;          // rand_float_abs() -> 0..1
constexpr uint32_t kLateFastCheck = 0x0C07EDF8;      // ai_late_phase_fast_check(step, player)

constexpr uint32_t kStepTarget = 2;                  // s8: player index whose AI heading is followed
constexpr int8_t kNoTarget = -2;
constexpr uint32_t kStepFastFlag = 40;               // word: the late-phase fast check's verdict (0/1)
constexpr uint32_t kTeamRank = 178;                  // s8 of the AI record
constexpr uint32_t kTeamHeading = 244;               // u16 of the AI record
constexpr uint32_t kWorldOwnerSide = 14504;          // word of the world record

constexpr int32_t kWideLimit = 20479, kWiderLimit = 28671;   // about 5/16 and 7/16 of a turn
constexpr int32_t kOctantsLimit = 12287;                     // 3/16 of a turn
constexpr float kPercent = 100.0f;

}  // namespace

// ai_heading_may_stand @0C07E85E: 1 when the step's heading may stand. A percentage roll (0..99) is compared with a
// threshold of 70 + 15 * AI rank - 5 * step mode. The step's heading (+28) is refreshed by its sub-flag (+33): 1 the
// start heading, 2 the AI heading, else the followed player's AI heading. With the world flag set it may always
// stand; otherwise the turn from the aimed heading (+16) to the heading rounded to an octant decides, against 3/16
// of a turn and a phase-dependent wide limit, together with the ball owner's side, the fast check's verdict, the
// stage and the roll.
int32_t ai_heading_may_stand(uint32_t step, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(28);   // five saved registers, the return address and the classifier's byte
    const float roll = call_game<float>(kRandomAbs) * kPercent;
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    const int32_t chance = static_cast<int32_t>(op_ftrc(roll));
    store<uint8_t>(frame[0], call_game<uint8_t>(kClassify, team + kTeamCategoryKey, player));

    const int32_t rank = load<int8_t>(team + kTeamRank);
    const int32_t mode = load<int8_t>(step + kStepMode);
    const int32_t threshold = (16 * rank - rank) - 5 * mode + 70;

    const uint8_t subFlag = load<uint8_t>(step + kStepSubFlag);
    if (subFlag == 1) {
        store<uint32_t>(step + kStepHeading, load<uint32_t>(step + kStepHeadingFrom));
    } else if (subFlag == 2) {
        store<uint32_t>(step + kStepHeading, load<uint16_t>(team + kTeamHeading));
    } else if (load<int8_t>(step + kStepTarget) != kNoTarget) {
        const int32_t target = load<int8_t>(step + kStepTarget);
        const uint32_t followed = load<uint32_t>(ctx + kContextPlayers + 4 * static_cast<uint32_t>(target));
        const uint32_t angle = call_game<uint32_t>(kAngleBiased, load<uint32_t>(followed + kPlayerTeam));
        store<uint32_t>(step + kStepHeading, angle & 0xFFFF);
    }
    store<uint32_t>(step + kStepFastFlag, call_game<int32_t>(kLateFastCheck, step, player) != 0 ? 1 : 0);

    const auto world_flag = [&]() { return load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldMatchFlag); };
    if (world_flag() == 1) return 1;

    const uint8_t phase = load<uint8_t>(step + kStepPhase);
    int32_t wide = kWideLimit;
    if ((phase == 3 || phase == 4) && load<uint8_t>(frame[0]) != 1) wide = kWiderLimit;

    const uint32_t rounded = round_to_octant(load<int32_t>(step + kStepHeading));
    const int32_t turn = static_cast<uint16_t>(angle_magnitude(rounded - load<uint32_t>(step + kStepHeadingTo)));
    const auto owner_is_own_side = [&]() {
        const int32_t side = load<int8_t>(player + kPlayerSide);
        return load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwnerSide) == side;
    };
    const auto roll_wins = [&]() { return (chance & 0xFF) > (threshold & 0xFF); };

    if (world_flag() == 1) return turn >= wide ? 0 : 1;
    if (load<int8_t>(step + kStepSubFlag) != 0 && turn < kOctantsLimit && owner_is_own_side()) return 1;

    if (load<uint32_t>(step + kStepFastFlag) == 1) {
        if (turn >= kOctantsLimit) return 0;
        if (owner_is_own_side()) return 1;
        if (turn >= kOctantsLimit) return 0;
        return roll_wins() ? 1 : 0;
    }
    if (load<uint8_t>(step + kStepStage) == 3) {
        if (turn < kOctantsLimit && owner_is_own_side()) return 1;
        if (turn >= wide) return 0;
        return roll_wins() ? 1 : 0;
    }
    const uint32_t aimed = load<uint32_t>(step + kStepHeadingTo);
    const int32_t swing = static_cast<uint16_t>(angle_magnitude(aimed - load<uint32_t>(step + kStepHeadingFrom)));
    if (turn < kOctantsLimit && owner_is_own_side()) return 1;
    if (!(turn >= wide)) {
        if (!(swing >= kOctantsLimit)) return 1;
        if (!(turn >= wide) && roll_wins()) return 1;
    }
    return load<uint32_t>(step + kStepSubWord) != 0 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07E62C, ai_stage_three_gate, game::player::stage_three_gate)
VS2_GAME_FUNCTION(0x0C07E6C0, ai_stage_two_gate, game::player::stage_two_gate)
VS2_GAME_FUNCTION(0x0C07E7AA, ai_late_phase_heading_check, game::player::late_phase_heading_check)
VS2_GAME_FUNCTION(0x0C07EA56, ai_heading_direction_check, game::player::heading_direction_check)
VS2_GAME_FUNCTION(0x0C07EB28, ai_pick_side_heading, game::player::pick_side_heading)
VS2_GAME_FUNCTION(0x0C07EDF8, ai_late_phase_fast_check, game::player::late_phase_fast_check)
VS2_GAME_FUNCTION(0x0C07EE72, ai_nudged_step_heading, game::player::nudged_step_heading)
VS2_GAME_FUNCTION(0x0C07F6A8, ai_choose_turn_headings, game::player::choose_turn_headings)
VS2_GAME_FUNCTION(0x0C07E85E, ai_heading_may_stand, game::player::ai_heading_may_stand)
