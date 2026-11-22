// Evaluation of a motion record against its base profile: the profile's polynomial-like coefficient floats are
// evaluated at the current step scale and stored into the record. Field names are by offset because the record's
// purpose has not been established beyond that.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Fields of the motion record (first parameter).
constexpr uint32_t kRowIndex = 132;       // byte: selects a 44-byte row inside the record
constexpr uint32_t kBaseProfile = 136;    // word: address of the base profile record
constexpr uint32_t kLimitValue = 140;     // float: compared with the profile's limit, then re-evaluated
constexpr uint32_t kCountValue = 144;     // word: integer result, clamped to the profile's +60
constexpr uint32_t kResultA = 152;        // float
constexpr uint32_t kResultB = 156;        // float, scaled by the signed byte at +174
constexpr uint32_t kSignedByte = 174;
constexpr uint32_t kResultC = 208;        // float
constexpr uint32_t kRowSize = 44;
constexpr uint32_t kRowScale = 8;         // float in a row: the step scale

// Fields of the base profile.
constexpr uint32_t kProfileLimit = 64;    // float
constexpr uint32_t kProfileMaxCount = 60; // word


// The profile's polynomial-like evaluation at the row's step scale s (read again before each result, since the row
// can overlap the record's own fields):
//   +208 = (B48 * s + B52) * s + B56     +140 = (B0 * s + B4) * s + B8
//   +144 = trunc(B12 * s + B16)          +152 = B20 * s + B24
void store_core_results(uint32_t record, uint32_t row) {
    const auto profile = [&]() { return load<uint32_t>(record + kBaseProfile); };
    const auto scale = [&]() { return load<float>(row + kRowScale); };
    const auto profile_float = [&](uint32_t offset) { return load<float>(profile() + offset); };
    {
        const float s = scale();
        const float low = profile_float(48) * s;
        const float high = profile_float(52) * s;
        store<float>(record + kResultC, s * low + high + profile_float(56));
    }
    {
        const float s = scale();
        const float low = profile_float(4) * s;
        const float high = profile_float(0) * s;
        store<float>(record + kLimitValue, s * high + low + profile_float(8));
    }
    store<uint32_t>(record + kCountValue, op_ftrc(scale() * profile_float(12) + profile_float(16)));
    store<float>(record + kResultA, scale() * profile_float(20) + profile_float(24));
}

// +156 = byte(+174) * (B28 * s + B32)
void store_signed_result(uint32_t record, uint32_t row) {
    const auto profile_float = [&](uint32_t offset) {
        return load<float>(load<uint32_t>(record + kBaseProfile) + offset);
    };
    const float sign = static_cast<float>(load<int8_t>(record + kSignedByte));
    const float value = load<float>(row + kRowScale) * profile_float(28) + profile_float(32);
    store<float>(record + kResultB, sign * value);
}

}  // namespace

// player_evaluate_motion @0C0B12B2: re-evaluates the record when its value at +140 exceeds the profile's limit (+64) or
// `force` is non-zero. Without `force` the row's scale is first multiplied by limit / value. The results are
//   +208 = (B48 * s + B52) * s + B56     +140 = (B0 * s + B4) * s + B8
//   +144 = trunc(B12 * s + B16)          +152 = B20 * s + B24
//   +156 = byte(+174) * (B28 * s + B32)
// with s the row scale and B the profile floats at the given offsets (the scale is read again before each
// result, since the row can overlap the record's own fields). Finally the count at +144 is clamped to the
// profile's word +60. The original leaves a stray value in its result register.
void evaluate_motion(uint32_t record, uint32_t force) {
    SavedMacl saved_macl;
    const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
    const auto profile = [&]() { return load<uint32_t>(record + kBaseProfile); };
    const auto profile_float = [&](uint32_t offset) { return load<float>(profile() + offset); };

    const bool above_limit = load<float>(record + kLimitValue) > profile_float(kProfileLimit);
    if (above_limit || force != 0) {
        if (force == 0) {
            const float ratio = profile_float(kProfileLimit) / load<float>(record + kLimitValue);
            store<float>(row + kRowScale, load<float>(row + kRowScale) * ratio);
        }
        store_core_results(record, row);
        store_signed_result(record, row);
    }
    if (load<int32_t>(record + kCountValue) > load<int32_t>(profile() + kProfileMaxCount)) {
        store<uint32_t>(record + kCountValue, load<uint32_t>(profile() + kProfileMaxCount));
    }
}

// player_start_motion_row @0C0B145A: fills the motion record's current 44-byte row (selected by byte +132) with a starting
// pose, then marks it consumed. Returns 1 when the follow-up update (sub_0c0b34cc) ran for a normal case and
// 0 when the row was set from a profile pose or the record is in one of the excluded configurations.
//   * Row byte +37 == 6: pose from the record's row for the player's slot (+14): floats +12 and +16 of that row.
//   * Else, team byte +766 == 39: floats +20 and +24 of that row.
//   In both cases the row's floats +0, +4 get the pose and +8 the ball distance; the update is skipped.
//   * Else the update runs unless the record is word +244 non-zero, the row byte +37 is 11, its profile is one
//     of five known profiles, or (context record +24 byte +10 == 5 and word +308 is zero).
int32_t start_motion_row(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kRowKind = 37;
    constexpr uint32_t kRowMark = 39;
    constexpr uint8_t kKindPose = 6;
    constexpr uint32_t kPlayerSlot = 14;
    constexpr uint32_t kTeamMode = 766;
    constexpr uint8_t kModePose = 39;
    constexpr uint32_t kRecordLocked = 244;
    constexpr uint32_t kRecordPending = 308;
    constexpr uint8_t kKindExcluded = 11;
    constexpr uint32_t kProfileTable = 0x0C135AE4;
    constexpr uint32_t kExcludedProfiles[] = {10944, 11136, 9984, 10080, 11424};  // offsets in kProfileTable
    constexpr uint32_t kContextState = 24;
    constexpr uint32_t kStateKind = 10;
    constexpr uint8_t kStateKindSpecial = 5;
    constexpr uint32_t kDistanceFunction = 0x0C0B13A8;  // ball_dist_to_point(record)
    constexpr uint32_t kUpdateFunction = 0x0C0B34CC;    // ball_motion_row_followup_update(record, player)
    constexpr int8_t kConsumed = -2;

    SavedMacl saved_macl;
    GuestFrame frame(24);  // four saved registers, the return address and MACL
    const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t profile = load<uint32_t>(record + kBaseProfile);
    int32_t result = 1;
    bool run_update = true;

    const auto pose_row = [&](uint32_t offset) {
        const int32_t slot = load<int8_t>(player + kPlayerSlot);
        return record + static_cast<uint32_t>(slot * static_cast<int32_t>(kRowSize)) + offset;
    };
    const auto start_pose = [&](uint32_t first, uint32_t second) {
        store<float>(row, load<float>(pose_row(first)));
        store<float>(row + 4, load<float>(pose_row(second)));
        store<float>(row + 8, call_game<float>(kDistanceFunction, record));
        run_update = false;
        result = 0;
    };

    if (load<uint8_t>(row + kRowKind) == kKindPose) {
        start_pose(12, 16);
    } else if (load<uint8_t>(team + kTeamMode) == kModePose) {
        start_pose(20, 24);
    } else {
        bool excluded = load<uint32_t>(record + kRecordLocked) != 0 || load<uint8_t>(row + kRowKind) == kKindExcluded;
        for (const uint32_t offset : kExcludedProfiles) excluded = excluded || profile == kProfileTable + offset;
        if (!excluded) {
            const uint32_t state = load<uint32_t>(context.address + kContextState);
            excluded = load<uint8_t>(state + kStateKind) == kStateKindSpecial &&
                       load<uint32_t>(record + kRecordPending) == 0;
        }
        if (excluded) result = 0;
    }
    store<int8_t>(row + kRowMark, kConsumed);
    if (run_update) call_game<void>(kUpdateFunction, record, player);
    return result;
}


// player_motion_row_verdict @0C0B0F30: verdict on the motion record's current row for player `other`: 1 (go), -1 (hold) or, for
// the special profiles, the team-mark sign. `record` is the motion record of the functions above; the row is the
// 44-byte row selected by byte +132.
//   * Mode byte +236 == 2: 1 unless the entry code is blocked.
//   * Row byte +37 zero: compares the side's two angles with the record's heading (+148); close on both and the
//     side lane byte == 1 swaps the answer taken from word +240.
//   * Otherwise the profile (+136) decides: two profiles give 0 for a team without byte +17, three profiles
//     return the team-mark sign, everything else follows the entry code.
int32_t row_verdict(uint32_t record, uint32_t other, ContextPointer context) {
    constexpr uint32_t kContextSides = 76;
    constexpr uint32_t kRecordHeading = 148;    // s16
    constexpr uint32_t kRecordMode = 236;       // byte
    constexpr uint32_t kRecordSwap = 240;       // word
    constexpr uint32_t kRowFlag = 37;           // s8
    constexpr uint32_t kSideAngleA = 84, kSideAngleB = 88;
    constexpr uint32_t kSideLaneA = 58, kSideLaneB = 59;
    constexpr uint32_t kPlayerSlot = 14;
    constexpr uint32_t kPlayerZ = 1144;
    constexpr uint32_t kTeamPlain = 17;         // s8
    constexpr uint32_t kProfileTable = 0x0C135AE4;
    constexpr uint32_t kPlainProfiles[] = {0x0C136084, 0x0C1360E4};
    constexpr uint32_t kMarkProfiles[] = {10656, 10752, 10848};   // offsets in kProfileTable
    constexpr uint32_t kEntryCodeBlocked = 0x0C0B1088;   // ai_entry_code_blocked(player): 0 when not blocked
    constexpr uint32_t kTeamMarkSign = 0x0C0B0A4C;       // player_team_mark_sign(player)
    constexpr int32_t kWideSpan = 16383, kNarrowSpan = 4095;
    constexpr uint8_t kModeBlockCheck = 2;

    SavedMacl saved_macl;
    GuestFrame frame(12);  // saved register, return address and MACL
    const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
    const auto blocked = [&]() { return (call_game<uint32_t>(kEntryCodeBlocked, other) & 0xFF) != 0; };
    const auto span = [](int32_t from, int32_t to) {
        const int32_t difference = static_cast<int16_t>(to - from);
        return static_cast<int32_t>(static_cast<uint16_t>(difference >= 0 ? difference : -difference));
    };

    if (load<uint8_t>(record + kRecordMode) == kModeBlockCheck) return blocked() ? -1 : 1;

    if (load<int8_t>(row + kRowFlag) == 0) {
        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + kPlayerSlot)));
        const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * slot);
        const int32_t heading = load<int16_t>(record + kRecordHeading);
        bool swap = false;
        if (span(heading, load<int32_t>(side + kSideAngleA)) >= kWideSpan) {
            swap = span(heading, load<int32_t>(side + kSideAngleB)) >= kNarrowSpan;
            if (!swap) {
                const uint32_t lane = load<float>(other + kPlayerZ) > 0.0f ? kSideLaneA : kSideLaneB;
                swap = load<int8_t>(side + lane) != 1;
            }
        }
        const bool has_swap = load<uint32_t>(record + kRecordSwap) != 0;
        return swap ? (has_swap ? -1 : 1) : (has_swap ? 1 : -1);
    }

    const uint32_t profile = load<uint32_t>(record + kBaseProfile);
    const uint32_t team = load<uint32_t>(other + Player::kTeamPointer);
    if (load<int8_t>(team + kTeamPlain) == 0 && (profile == kPlainProfiles[0] || profile == kPlainProfiles[1])) {
        return 0;
    }
    for (const uint32_t offset : kMarkProfiles) {
        if (profile == kProfileTable + offset) return static_cast<int32_t>(call_game<uint32_t>(kTeamMarkSign, other));
    }
    return blocked() ? 1 : -1;
}


// player_advance_motion @0C0B1110: one motion step: for the ramp profile the row's scale is first clamped into
// [B68, 1.1 * B72]; then the profile is evaluated like evaluate_motion does. For player actions of kind 12 or 16 the
// signed byte at +174 is refreshed from row_verdict before the signed result is stored. Finally, when the mode
// byte (+236) is set, the row is the pose row or the flag bytes +281/+282 read 1 and 2, the heading word (+148)
// is moved back by the profile's third polynomial.
void advance_motion(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kRampProfile = 0x0C137524;
    constexpr uint32_t kRowVerdict = 0x0C0B0F30;   // player_motion_row_verdict(record, player)
    constexpr uint32_t kContextKinds = 56;      // word: address of the object table (one word per object)
    constexpr uint32_t kPlayerCode = 68;           // s16
    constexpr uint32_t kKindCode = 100;            // word
    constexpr uint32_t kRecordHeading = 148;       // word
    constexpr uint32_t kRecordMode = 236;          // byte
    constexpr uint32_t kRecordFlagA = 281, kRecordFlagB = 282;
    constexpr uint32_t kRowKind = 37;
    constexpr uint32_t kProfileMin = 68, kProfileMax = 72;
    constexpr uint8_t kKindPose = 6;
    constexpr uint32_t kCodeA = 12, kCodeB = 16;
    constexpr float kOverscale = 0x1.199998p+0f;   // game value 1.1 (0x3F8CCCCC)

    SavedMacl saved_macl;
    GuestFrame frame(16);  // r13, r12, return address and MACL
    const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
    const auto profile = [&]() { return load<uint32_t>(record + kBaseProfile); };
    const auto profile_float = [&](uint32_t offset) { return load<float>(profile() + offset); };

    if (profile() == kRampProfile) {
        if (load<float>(row + kRowScale) > profile_float(kProfileMax) * kOverscale) {
            store<float>(row + kRowScale, profile_float(kProfileMax) * kOverscale);
        } else if (profile_float(kProfileMin) > load<float>(row + kRowScale)) {
            store<float>(row + kRowScale, profile_float(kProfileMin));
        }
    }
    store_core_results(record, row);

    const uint32_t kind_slot = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerCode)));
    const uint32_t kind = load<uint32_t>(load<uint32_t>(context.address + kContextKinds) + 4 * kind_slot);
    const uint32_t code = load<uint32_t>(kind + kKindCode);
    if (code == kCodeA || code == kCodeB) {
        store<int8_t>(record + kSignedByte, static_cast<int8_t>(call_game<int32_t>(kRowVerdict, record, player)));
    }
    store_signed_result(record, row);

    if (load<int8_t>(record + kRecordMode) != 0 || load<uint8_t>(row + kRowKind) == kKindPose ||
        (load<int8_t>(record + kRecordFlagA) == 1 && load<uint8_t>(record + kRecordFlagB) == 2)) {
        const float sign = static_cast<float>(load<int8_t>(record + kSignedByte));
        const float s = load<float>(row + kRowScale);
        const float low = profile_float(36) * s;
        const float high = profile_float(40) * s;
        const float polynomial = s * low + high + profile_float(44);
        const uint32_t shift = op_ftrc(sign * polynomial);
        store<uint32_t>(record + kRecordHeading, (load<uint32_t>(record + kRecordHeading) - shift) & 0xFFFF);
    }
}


// player_count_lane_settled @0C0B1C30: counts consecutive checks in which the side's lane byte (+60 while the player is on the
// positive x half, else +61) equals 3 both now and for the position shifted 4 side units along x: byte +289 of the
// motion record counts them and the third one reports the player's slot (+14) to the score text routine (a tail
// call). Any miss resets the counter.
void count_settled(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kContextSides = 76;
    constexpr uint32_t kRecordCounter = 289;
    constexpr uint32_t kPlayerSlot = 14;
    constexpr uint32_t kPlayerX = 1136;
    constexpr uint32_t kSideLaneNear = 60, kSideLaneFar = 61;
    constexpr uint32_t kSideReach = 76;
    constexpr uint32_t kGoalCrowdReaction = 0x0C094618;   // match_goal_crowd_reaction(code)
    constexpr float kReachScale = 4.0f;
    constexpr int8_t kLaneSettled = 3;
    constexpr uint8_t kSettledCount = 3;

    uint32_t slot_code;
    {
        SavedMacl saved_macl;
        const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
        const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * slot);
        const float x = load<float>(player + kPlayerX);
        const auto lane = [&](bool positive) { return load<int8_t>(side + (positive ? kSideLaneNear : kSideLaneFar)); };
        const bool settled = lane(x > 0.0f) == kLaneSettled &&
                             lane(load<float>(row) > kReachScale * load<float>(side + kSideReach) + x) == kLaneSettled;
        if (!settled) {
            store<uint8_t>(record + kRecordCounter, 0);
            return;
        }
        store<int8_t>(record + kRecordCounter, static_cast<int8_t>(load<int8_t>(record + kRecordCounter) + 1));
        if (load<uint8_t>(record + kRecordCounter) < kSettledCount) return;
        slot_code = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    }
    tail_call_game<void>(kGoalCrowdReaction, slot_code);
}


// player_start_second_motion_row @0C0B0570: starts the motion record's second row (index 2) with `mode` (stored at +173): the row gets
// kind 3, scale 7.0 and, for mode 2, the side's mark byte (+796) and a begin-record call; the heading word (+148)
// is the side's angle (+112) plus a quarter-turn-ish offset of +-88 degrees (the sign from player flag bit 1) and is
// handed to the predicted-position routine. The profile is then the ramp profile, evaluated as in evaluate_motion
// but with the signed result cleared, and the count / limit words are clamped to the profile.
void start_second_row(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kContextSides = 76;
    constexpr uint32_t kRecordMode = 173;
    constexpr uint32_t kRecordHeading = 148;
    constexpr uint32_t kRowKind = 37, kRowMark = 39;
    constexpr uint32_t kSideMark = 796, kSideAngle = 112;
    constexpr uint32_t kPlayerSlot = 14, kPlayerFlags = 24;
    constexpr uint32_t kRampProfile = 0x0C137824;
    constexpr uint32_t kBeginRecord = 0x0C0B06EC;      // ai_begin_record_for_source(record, player)
    constexpr uint32_t kStorePrediction = 0x0C0B0C74;  // ball_store_predicted_pos(record, heading, scale, 0, 0)
    constexpr uint32_t kProfileMaxCount = 60, kProfileMaxLimit = 64;
    constexpr uint8_t kSecondRow = 2, kRowKindStart = 3, kModeBegin = 2;
    constexpr float kStartScale = 7.0f;
    constexpr float kTurnDegrees = 88.0f;
    constexpr float kDegreesToAngle = 0x1.6c16c0p+7f;  // 65536 / 360 (0x43360B60)

    SavedMacl saved_macl;
    GuestFrame frame(28);  // four saved registers, saved fr15, the return address and MACL
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * slot);
    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(mode));
    store<uint8_t>(record + kRowIndex, kSecondRow);
    store<uint32_t>(record + kBaseProfile, kRampProfile);
    const uint32_t row = record + kRowSize * load<uint8_t>(record + kRowIndex);
    store<uint8_t>(row + kRowKind, kRowKindStart);
    if (load<uint8_t>(record + kRecordMode) == kModeBegin) {
        store<int8_t>(row + kRowMark, load<int8_t>(side + kSideMark));
        call_game<void>(kBeginRecord, record, player);
    }
    store<float>(row + kRowScale, kStartScale);
    const float turn = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0 ? kTurnDegrees : -kTurnDegrees;
    store<uint32_t>(record + kRecordHeading, op_ftrc((load<float>(side + kSideAngle) + turn) * kDegreesToAngle));
    call_game<void>(kStorePrediction, record, load<uint32_t>(record + kRecordHeading), load<float>(row + kRowScale),
                    0.0f, 0.0f);

    store_core_results(record, row);
    store<float>(record + kResultB, 0.0f);
    const uint32_t profile = load<uint32_t>(record + kBaseProfile);
    if (load<int32_t>(record + kCountValue) > load<int32_t>(profile + kProfileMaxCount)) {
        store<uint32_t>(record + kCountValue, load<uint32_t>(load<uint32_t>(record + kBaseProfile) + kProfileMaxCount));
    }
    if (load<float>(record + kLimitValue) > load<float>(load<uint32_t>(record + kBaseProfile) + kProfileMaxLimit)) {
        store<float>(record + kLimitValue, load<float>(load<uint32_t>(record + kBaseProfile) + kProfileMaxLimit));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B12B2, player_evaluate_motion, game::player::evaluate_motion)
VS2_GAME_FUNCTION(0x0C0B145A, player_start_motion_row, game::player::start_motion_row)
VS2_GAME_FUNCTION(0x0C0B0F30, player_motion_row_verdict, game::player::row_verdict)
VS2_GAME_FUNCTION(0x0C0B1110, player_advance_motion, game::player::advance_motion)
VS2_GAME_FUNCTION(0x0C0B1C30, player_count_lane_settled, game::player::count_settled)
VS2_GAME_FUNCTION(0x0C0B0570, player_start_second_motion_row, game::player::start_second_row)
