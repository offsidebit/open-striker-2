// The per-frame step of an intercept slot of a player's state record (sub_0c0a10e2, called by the slot steps and
// ai_defend_enter). The record holds a target point (+160/+164/+168) and the time index (+144) at which the ball
// is predicted there. Each frame the step
//  * grades the distance from a point 0.6 ahead of the player to the target point into a band (+18: within 1, 2 or
//    2.8, or beyond) and raises a "far" flag (+34) past a radius that depends on the record's mode words,
//  * judges the interception (+19: 1 reachable, 2 not) from the band's row of the reach table 0C192F30, the time
//    index and the +20 value of the world's event ring at that index,
//  * counts down +102 and, when the player's action has run out, resets the record and re-enters slot 8,
//  * and drops the record once the predicted time has passed.
// What +17, the ring's +20 value and the reach table rows mean in the match is not established; the names describe
// the mechanics.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOffsetByAngle = 0x0C0A46E0;     // math_offset_point_by_angle(record, &x, &z, x, z, distance)
constexpr uint32_t kCopyPoseAnimation = 0x0C0E0106; // player_copy_pose_animation(player, 0)
constexpr uint32_t kSetSlot = 0x0C09CB96;           // player_set_action_slot(record, slot); reads the context
constexpr uint32_t kClearStateRecord = 0x0C09C840;  // player_clear_state_record(record)

// Saved r8..r13 (24), fr15, pr and macl (12), then the two words math_offset_point_by_angle writes.
constexpr uint32_t kFrameBytes = 24 + 12 + 8;
constexpr uint32_t kLocalX = 0, kLocalZ = 4;

// The state record handed in.
constexpr uint32_t kRecordPlayer = 0;       // word: the player record
constexpr uint32_t kRecordAi = 4;           // word: the player's AI record
constexpr uint32_t kRecordOwnMode = 8;      // u8: 1 keeps the record when the time has passed
constexpr uint32_t kRecordReentered = 9;    // u8: set to 1 when slot 8 is re-entered
constexpr uint32_t kRecordActive = 16;      // u8
constexpr uint32_t kRecordKind = 17;        // u8: compared with the reach table's limits
constexpr uint32_t kRecordBand = 18;        // u8: distance band 0..3
constexpr uint32_t kRecordVerdict = 19;     // u8: 0 reset, 1 reachable, 2 not reachable
constexpr uint32_t kRecordWord24 = 24, kRecordWord36 = 36, kRecordWord40 = 40;
constexpr uint32_t kRecordFar = 34;         // s8: 0 near, 1 far, 2 waiting
constexpr uint32_t kRecordHold = 52;        // word: set to 1 when the player holds near the centre line
constexpr uint32_t kRecordStop = 56;        // word: non-zero stops the step
constexpr uint32_t kRecordActionHeld = 81; // s8: non-zero keeps an ending action from resetting the record
constexpr uint32_t kRecordPaused = 61;      // u8: non-zero pauses the step
constexpr uint32_t kRecordPoseCopied = 62;  // u8: set to 1 with the pose animation copy
constexpr uint32_t kRecordWord76 = 76;
constexpr uint32_t kRecordModeA = 84, kRecordModeB = 96;  // words selecting the "far" radius
constexpr uint32_t kRecordWord100 = 100;    // u8
constexpr uint32_t kRecordCountdown = 102;  // u8: counted down each frame
constexpr uint32_t kRecordTurn = 120;       // s16: 360 when the side option is set, else 0
constexpr uint32_t kRecordScale = 124;      // float: reset to 1
constexpr uint32_t kRecordTime = 144;       // s32: time index of the interception (ring slot & 511)
constexpr uint32_t kRecordTargetX = 160, kRecordTargetY = 164, kRecordTargetZ = 168;

// The player record and the AI record.
constexpr uint32_t kPlayerSide = 14;        // s8
constexpr uint32_t kPlayerAnimation = 68;   // s16: 867 marks the action's end
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiAction = 628;         // word: the current action record (u8 +16 type, u8 +17 kind)
constexpr uint32_t kAiDelay = 264;          // word: set to 25 while the action runs
constexpr uint32_t kActionType = 16, kActionKind = 17;
constexpr uint8_t kActionTypeEnding = 20, kActionKindPose = 79;
constexpr int16_t kAnimationEnd = 867;
constexpr uint32_t kActionDelay = 25;

// Context and world.
constexpr uint32_t kCtxOptions = 0x0C;      // pointer: options; per side 36 bytes from +36, byte +24 a turn option
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kOptionTurn = 24;
constexpr uint32_t kWorldTime = 4;          // s32: the current time index
constexpr uint32_t kWorldRingReady = 24;    // word: non-zero once the event ring can be searched
constexpr uint32_t kWorldRing = 152;        // the event ring: 512 entries of 28 bytes (x, y, z at +8/+12/+16)
constexpr uint32_t kRingEntrySize = 28, kRingMask = 511, kRingValue = 20;

// The reach table: one 28-byte row per distance band - two u16 kind limits, then three 8-byte entries
// {u16 earliest, u16 latest, float limit}: +4 for kinds up to the limit at +2, +12 for higher kinds below the
// limit at +0, +20 for the rest.
constexpr uint32_t kReachTable = 0x0C192F30;
constexpr uint32_t kReachRowSize = 28;
constexpr uint32_t kRowLimitA = 0, kRowLimitB = 2;
constexpr uint32_t kRowLow = 4, kRowMiddle = 12, kRowHigh = 20;
constexpr uint32_t kEntryEarliest = 0, kEntryLatest = 2, kEntryLimit = 4;

constexpr float kAheadDistance = 0x1.333332p-1f;     // 0.6 (0x3F199999)
constexpr float kBandSquared1 = 1.0f, kBandSquared2 = 4.0f;
constexpr float kBandSquared3 = 0x1.F5C28Ep+2f;      // 2.8^2 = 7.84 (0x40FAE147)
constexpr float kFarSquaredA = 0x1.BAAE7Ap+4f;       // 5.26^2 = 27.67 (0x41DD573D)
constexpr float kFarSquaredB = 0x1.1B51A8p+3f;       // 8.8537 (0x410DA8D4)
constexpr float kFarSquaredIdle = 0x1.F5CFA6p+3f;    // 3.96^2 = 15.68 (0x417AE7D3)
constexpr float kWideX = 0x1.9D9998p+5f;             // 51.7 (0x424ECCCC)
constexpr float kWideValue = 0x1.CE38E0p+2f;         // 7.2222 (0x40E71C70)
constexpr float kWideHeight = 0x1.666666p-2f;        // 0.35 (0x3EB33333)
constexpr float kOutsideX = 0x1.A0CCCCp+5f;          // 52.1 (0x42506666)
constexpr float kCentreBand = 0x1.999998p-2f;        // 0.4 (0x3ECCCCCC)
constexpr uint8_t kKindOutside = 5;
constexpr int32_t kSoonTime = 30, kWaitTimeMax = 48, kHoldTimeMax = 32;
constexpr int16_t kSideTurn = 360;

constexpr uint8_t kVerdictReset = 0, kVerdictReachable = 1, kVerdictUnreachable = 2;
constexpr uint8_t kBandOutside = 3;

// The distance band of a squared distance.
uint8_t distance_band(float squared) {
    if (kBandSquared1 > squared) return 0;
    if (kBandSquared2 > squared) return 1;
    if (kBandSquared3 > squared) return 2;
    return kBandOutside;
}

// The reach-table entry for the record's band and kind (the limit at +2 is tested first, with "above", then the
// one at +0 with "at least"; the kind is re-read for each).
uint32_t reach_entry(uint32_t record) {
    const uint32_t row = kReachTable + multiply_u16(kReachRowSize, load<uint8_t>(record + kRecordBand));
    if (!(load<uint8_t>(record + kRecordKind) > load<uint16_t>(row + kRowLimitB))) return row + kRowLow;
    if (!(load<uint8_t>(record + kRecordKind) >= load<uint16_t>(row + kRowLimitA))) return row + kRowMiddle;
    return row + kRowHigh;
}

// +19: reachable when the time index is past the entry's earliest time and either past its latest or the ring
// value is below the entry's limit; out wide on a raised ball it is not.
void judge(uint32_t record, uint32_t world, float ringValue) {
    if (load<uint8_t>(record + kRecordBand) == kBandOutside) {
        store<uint8_t>(record + kRecordVerdict, kVerdictUnreachable);
        return;
    }
    const uint32_t entry = reach_entry(record);
    if (load<uint32_t>(world + kWorldRingReady) == 0) {
        store<uint8_t>(record + kRecordVerdict, kVerdictReachable);
        return;
    }
    const int32_t time = load<int32_t>(record + kRecordTime);
    if (!(time > static_cast<int32_t>(load<uint16_t>(entry + kEntryEarliest))) ||
        (!(time > static_cast<int32_t>(load<uint16_t>(entry + kEntryLatest))) &&
         !(load<float>(entry + kEntryLimit) > ringValue))) {
        store<uint8_t>(record + kRecordVerdict, kVerdictUnreachable);
        return;
    }
    store<uint8_t>(record + kRecordVerdict, kVerdictReachable);
    if (load<uint8_t>(record + kRecordBand) != 0 && std::fabs(load<float>(record + kRecordTargetX)) > kWideX &&
        ringValue > kWideValue) {
        if (load<uint8_t>(record + kRecordBand) != 1 || load<float>(record + kRecordTargetY) > kWideHeight)
            store<uint8_t>(record + kRecordVerdict, kVerdictUnreachable);
    }
    if (std::fabs(load<float>(record + kRecordTargetX)) > kOutsideX &&
        load<uint8_t>(record + kRecordKind) == kKindOutside)
        store<uint8_t>(record + kRecordVerdict, kVerdictUnreachable);
}

void track_target(uint32_t record, uint32_t player, MatchContext ctx, const GuestFrame& frame) {
    call_game(kOffsetByAngle, record, frame[kLocalX], frame[kLocalZ], load<float>(player + kPlayerX),
              load<float>(player + kPlayerZ), kAheadDistance);
    const float dx = load<float>(frame[kLocalX]) - load<float>(record + kRecordTargetX);
    const float dz = load<float>(frame[kLocalZ]) - load<float>(record + kRecordTargetZ);
    const float squared = gfx::vector_unit::planar_length_squared(dx, dz);
    store<uint8_t>(record + kRecordBand, distance_band(squared));

    store<int8_t>(record + kRecordFar, 0);
    const float farSquared = load<uint32_t>(record + kRecordModeB) == 0   ? kFarSquaredIdle
                             : load<uint32_t>(record + kRecordModeA) == 0 ? kFarSquaredB
                                                                          : kFarSquaredA;
    if (squared > farSquared) store<int8_t>(record + kRecordFar, 1);

    const uint32_t slot = load<uint32_t>(record + kRecordTime) & kRingMask;
    const uint32_t entry = ctx.world() + kWorldRing + multiply_32(kRingEntrySize, slot);
    judge(record, ctx.world(), load<float>(entry + kRingValue));

    // With mode word 24 set, band 2 or 3 is forced back to 1 and the far flag raised (the band is rewritten
    // before the flag, as the original does), and a lower band raises the flag when the time is near.
    if (load<uint32_t>(record + kRecordWord24) != 0) {
        if (load<uint8_t>(record + kRecordBand) >= 2) {
            store<uint8_t>(record + kRecordBand, 1);
            store<int8_t>(record + kRecordFar, 1);
        } else if (!(load<int32_t>(record + kRecordTime) >= kSoonTime)) {
            store<int8_t>(record + kRecordFar, 1);
        }
    }

    // A record of its own mode that cannot reach a nearby target waits (far = 2) while the countdown runs, or holds
    // near the centre line when the target is close in time.
    if (load<int8_t>(record + kRecordFar) != 0 || load<uint32_t>(record + kRecordModeB) != 0 ||
        load<uint8_t>(record + kRecordOwnMode) != 1 || load<uint8_t>(record + kRecordVerdict) != kVerdictUnreachable ||
        !(load<uint8_t>(record + kRecordBand) >= 1))
        return;
    if (load<int8_t>(record + kRecordFar) == 0 && load<int32_t>(record + kRecordTime) > 0 &&
        !(load<int32_t>(record + kRecordTime) > kWaitTimeMax) && load<uint8_t>(record + kRecordCountdown) > 0)
        store<int8_t>(record + kRecordFar, 2);
    if (load<int8_t>(record + kRecordFar) == 0 && kCentreBand > std::fabs(load<float>(player + kPlayerZ)) &&
        !(load<int32_t>(record + kRecordTime) >= kHoldTimeMax) && load<uint8_t>(record + kRecordBand) == kBandOutside)
        store<uint32_t>(record + kRecordHold, 1);
}

// The player's action has ended: clear the record's state and re-enter slot 8.
void reset_and_reenter(uint32_t record, uint32_t player, uint32_t action, ContextPointer context) {
    store<uint8_t>(record + kRecordVerdict, kVerdictReset);
    store<uint32_t>(record + kRecordWord76, 0);
    store<uint32_t>(record + kRecordHold, 0);
    store<uint32_t>(record + kRecordWord24, 0);
    store<uint32_t>(record + kRecordWord40, 0);
    store<uint32_t>(record + kRecordWord36, 0);
    store<float>(record + kRecordScale, 1.0f);
    store<uint8_t>(record + kRecordPaused, 0);
    store<uint8_t>(record + kRecordActive, 1);

    const uint32_t side = signed_index(load<int8_t>(player + kPlayerSide));
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    const bool turnOption = load<int8_t>(options + kOptionSides + kOptionSideSize * side + kOptionTurn) != 0;
    store<int16_t>(record + kRecordTurn, turnOption ? kSideTurn : 0);

    if (load<uint8_t>(action + kActionKind) == kActionKindPose) {
        call_game(kCopyPoseAnimation, player, 0u);
        store<uint8_t>(record + kRecordPoseCopied, 1);
    }
    call_game(kSetSlot, record, 8u);
    store<uint8_t>(record + kRecordReentered, 1);
}

}  // namespace

void intercept_step(uint32_t record, ContextPointer context) {
    SavedMacl savedMacl;   // the original pushes MACL around its multiplications
    GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);

    if (load<uint32_t>(record + kRecordStop) != 0) {
        store<uint8_t>(record + kRecordActive, 0);
        store<uint8_t>(record + kRecordBand, 1);
        store<uint8_t>(record + kRecordVerdict, kVerdictReachable);
    } else if (load<uint8_t>(record + kRecordPaused) != 0) {
        store<uint8_t>(record + kRecordBand, 0);
        store<uint8_t>(record + kRecordVerdict, kVerdictReachable);
    } else {
        track_target(record, player, ctx, frame);
        if (load<uint8_t>(record + kRecordCountdown) > 0)
            store<int8_t>(record + kRecordCountdown, static_cast<int8_t>(load<int8_t>(record + kRecordCountdown) - 1));
    }

    const uint32_t action = load<uint32_t>(ai + kAiAction);
    const bool ended = (load<uint8_t>(action + kActionType) == kActionTypeEnding &&
                        load<int8_t>(record + kRecordActionHeld) == 0) ||
                       load<int16_t>(player + kPlayerAnimation) == kAnimationEnd;
    if (ended)
        reset_and_reenter(record, player, action, context);
    else
        store<uint32_t>(ai + kAiDelay, kActionDelay);

    // Once the predicted time has passed the record is given up (kept, with two bytes cleared, in its own mode).
    const int32_t time = load<int32_t>(record + kRecordTime);
    if (time == 0 || !(load<int32_t>(ctx.world() + kWorldTime) > time)) return;
    if (load<uint8_t>(record + kRecordOwnMode) == 1) {
        store<uint8_t>(record + kRecordWord100, 0);
        store<uint8_t>(record + kRecordCountdown, 0);
    } else {
        call_game(kClearStateRecord, record);
        call_game(kSetSlot, record, 0u);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A10E2, ai_intercept_step, game::player::intercept_step)
