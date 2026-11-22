// The follow-up update of a ball action record's current motion row (run by player_start_motion_row): it turns the
// record's heading word (+148) by small amounts chosen from the player's object kind, the entry kind, the record's
// profile row (+136, a row of the profile table 0C135AE4) and the eight-way action codes of the AI record's
// directions, or picks a row of the selector table 0C138850 that gives the turn and two flags; then it rescales the
// record by the heading and places the row's two points around the player along the new heading. The meaning of
// the codes, rows and flags in the match is not established; the names describe the mechanics.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCodeBlocked = 0x0C0B1088;      // ai_entry_code_blocked(player) -> u8 0 or 1
constexpr uint32_t kClassifyAction = 0x0C0B1D92;   // ball_classify_action(side, angle) -> class
constexpr uint32_t kCodeFromAngle = 0x0C0B1DF8;    // player_action_code_from_angle(side, angle) -> code 0..7
constexpr uint32_t kScaleByHeading = 0x0C0B3BC2;   // player_scale_by_heading(record)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &a, &b, a0, b0, radius)
constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z) -> flag

// Saved r8..r13, fr14, fr15, pr and MACL, plus 32 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 2 * 4 + 4 + 4 + 32;
constexpr uint32_t kPointX = 8, kPointZ = 12;      // math_polar_offset16's results for the row points
constexpr uint32_t kProbeX = 20, kProbeZ = 24;     // and for the probe of the selector's flag

// The match context (r14).
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxFocus = 24;
constexpr uint32_t kCtxObjects = 56;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kFocusKind = 10;        // u8
constexpr uint8_t kFocusKindNear = 5;
constexpr uint32_t kObjectKind = 17;       // s8 of the player's state object

// The ball action record.
constexpr uint32_t kRecordEntries = 0, kEntrySize = 44;
constexpr uint32_t kRecordEntryIndex = 132;  // u8
constexpr uint32_t kRecordProfileRow = 136;  // word: a row of the profile table
constexpr uint32_t kRecordHeading = 148;     // word holding a 16-bit heading
constexpr uint32_t kRecordReach = 184;       // float: copied to the entry's +8
constexpr uint32_t kRecordRadius = 196;      // float: distance of the first row point
constexpr uint32_t kRecordPointX = 200, kRecordPointZ = 204;  // floats: the first row point
constexpr uint32_t kRecordSelectorTurn = 216;  // word: the extra turn of selector row 3
constexpr uint32_t kRecordFlagB = 240, kRecordFlagA = 244;  // words from the selector row
constexpr uint32_t kRecordSelector = 248;    // s8: selector row, -1 for none

// An entry of the record.
constexpr uint32_t kEntryX = 0, kEntryZ = 4;  // floats: the second row point
constexpr uint32_t kEntryReach = 8;           // float: its distance
constexpr uint32_t kEntryKind = 37;           // u8

// The player record and its AI record.
constexpr uint32_t kPlayerSide = 14;      // s8
constexpr uint32_t kPlayerState = 68;     // s16: index into the context's objects
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiKind = 65;          // s8
constexpr uint32_t kAiSpeedClass = 177;   // s8: picks the selector row's column (3, 2, 1, other)
constexpr uint32_t kAiDirectionA = 660, kAiDirectionB = 680;  // words: angles
constexpr uint32_t kTeamKind = 728;       // u8

// Profile rows the turns depend on.
constexpr uint32_t kProfileTable = 0x0C135AE4;
constexpr uint32_t kRowWideA = kProfileTable + 10848, kRowWideB = kProfileTable + 10752;
constexpr uint32_t kRowLaneA = kProfileTable + 9984, kRowLaneB = kProfileTable + 10080;
constexpr uint32_t kRowSingle = kProfileTable + 960;
constexpr uint32_t kRowCodedA = 0x0C1385A4, kRowCodedB = 0x0C138664;  // entry kind 13: code-driven turns
constexpr uint32_t kRowShallow = 0x0C138424;                         // entry kind 13: a 4 degree turn
// Selector rows: four words (the turn for speed class 3, 2, 1, other) and the two flags.
constexpr uint32_t kSelectorTable = 0x0C138850, kSelectorRowSize = 24;
constexpr uint32_t kSelectorFlagA = 16, kSelectorFlagB = 20;
constexpr int8_t kSelectorNone = -1, kSelectorTurning = 3;
constexpr uint32_t kSelectorExtraRow = 4;

constexpr uint8_t kObjectKindSpin = 49;
constexpr uint8_t kObjectKindsFixed[] = {30, 44, 48};
constexpr uint8_t kEntryKindCoded = 13;
constexpr uint8_t kTeamKindNoFlag2 = 2, kTeamKindNoFlag3 = 3;
constexpr uint32_t kClassFlagInside = 0x2;

constexpr float kDegree = 0x1.6c16cp+7f;  // 182.04443 (0x43360B60): heading units per degree
constexpr float kWideTurn = 22.5f, kShallowTurn = 4.0f;
constexpr float kSideLine = 17.0f;
constexpr uint32_t kQuarterLeft = 16384, kQuarterRight = 49152;

// Turns the record's heading word by `delta` (16-bit arithmetic; the word gets the 16-bit result).
void turn(uint32_t record, uint32_t delta) {
    store<uint32_t>(record + kRecordHeading, (load<uint32_t>(record + kRecordHeading) + delta) & 0xFFFF);
}

uint8_t code_blocked(uint32_t player) { return static_cast<uint8_t>(call_game<uint32_t>(kCodeBlocked, player)); }

// Object kind 49: a fixed 4095 turn, left for AI kinds 2..4 and right for 6..8.
void turn_spin(uint32_t record, uint32_t ai) {
    const uint8_t kind = load<uint8_t>(ai + kAiKind);
    if (kind == 2 || kind == 3 || kind == 4)
        turn(record, 4095);
    else if (kind == 8 || kind == 7 || kind == 6)
        turn(record, 61441);
}

// Entry kind 13: turns from the action codes of the AI record's two directions.
void turn_coded(uint32_t record, uint32_t player, uint32_t ai) {
    const uint8_t laneClass = static_cast<uint8_t>(call_game<uint32_t>(
        kClassifyAction, int32_t{load<int8_t>(player + kPlayerSide)}, load<uint32_t>(record + kRecordHeading)));
    const uint8_t codeA = static_cast<uint8_t>(call_game<uint32_t>(
        kCodeFromAngle, int32_t{load<int8_t>(player + kPlayerSide)}, load<uint32_t>(ai + kAiDirectionA)));
    const uint8_t codeB = static_cast<uint8_t>(call_game<uint32_t>(
        kCodeFromAngle, int32_t{load<int8_t>(player + kPlayerSide)}, load<uint32_t>(ai + kAiDirectionB)));

    if (load<uint32_t>(record + kRecordProfileRow) == kRowCodedA ||
        load<uint32_t>(record + kRecordProfileRow) == kRowCodedB) {
        if (codeA == 2 && codeB == 1 && code_blocked(player) == 0)
            turn(record, 2047);
        else if (codeA == 6 && codeB == 7 && code_blocked(player) == 1)
            turn(record, 63489);
        return;
    }
    if (codeA == 0) {
        if (codeB == 1)
            turn(record, 1046);
        else if (codeB == 7)
            turn(record, 64490);
        return;
    }
    float degrees;
    if (laneClass == 0)
        degrees = kWideTurn;
    else if (load<uint32_t>(record + kRecordProfileRow) == kRowShallow)
        degrees = kShallowTurn;
    else
        degrees = 0.0f;
    const uint8_t blocked = code_blocked(player);
    const uint32_t amount = op_ftrc(degrees * kDegree);
    if (blocked == 1) {
        if ((codeA == 6 && codeB == 7) || (codeA == 7 && codeB == 0)) turn(record, 0u - amount);
    } else if (blocked == 0) {
        if ((codeA == 2 && codeB == 1) || (codeA == 1 && codeB == 0)) turn(record, amount);
    }
}

// The selector row for an action code of 1 (sign +1) or 7 (sign -1, AI kinds 2 and 8 swapped): AI kind `near`
// takes 2 or 6 by the entry kind, kind `far` takes 3 without an entry kind, else 7 on the lane rows, else 5; other
// AI kinds take 1 on the single row, 0 without an entry kind, else 5.
void choose_selector(uint32_t record, uint32_t ai, uint32_t entry, uint32_t profileRow, int8_t nearKind,
                     int8_t farKind) {
    const int8_t kind = load<int8_t>(ai + kAiKind);
    int8_t selector;
    if (kind == nearKind) {
        selector = load<int8_t>(entry + kEntryKind) == 0 ? 2 : 6;
    } else if (kind == farKind) {
        if (load<int8_t>(entry + kEntryKind) == 0)
            selector = kSelectorTurning;
        else if (profileRow == kRowLaneA || profileRow == kRowLaneB)
            selector = 7;
        else
            selector = 5;
    } else if (load<uint32_t>(record + kRecordProfileRow) == kRowSingle) {
        selector = 1;
    } else {
        selector = load<int8_t>(entry + kEntryKind) == 0 ? 0 : 5;
    }
    store<int8_t>(record + kRecordSelector, selector);
}

// The column of a selector row for the AI record's speed class.
uint32_t speed_column(uint8_t speedClass) {
    if (speedClass == 3) return 0;
    if (speedClass == 2) return 4;
    if (speedClass == 1) return 8;
    return 12;
}

// Any other entry kind: fixed turns on the two wide profile rows, otherwise the selector row of the heading's
// action code, then a nudge off the exact quarter turns near the side lines (|ball z| beyond 17).
void turn_by_profile(ContextPointer context, const GuestFrame& frame, uint32_t record, uint32_t player, uint32_t ai,
                     uint32_t entry, uint32_t team, int8_t sideByte) {
    if (load<uint32_t>(record + kRecordProfileRow) == kRowWideA) {
        turn(record, code_blocked(player) == 1 ? 728 : 64808);
        return;
    }
    if (load<uint32_t>(record + kRecordProfileRow) == kRowWideB) {
        turn(record, code_blocked(player) == 0 ? 1092 : 64444);
        return;
    }

    const uint8_t speedClass = static_cast<uint8_t>(load<int8_t>(ai + kAiSpeedClass));
    const uint8_t code = static_cast<uint8_t>(call_game<uint32_t>(
        kCodeFromAngle, uint32_t{static_cast<uint8_t>(sideByte)}, load<uint32_t>(record + kRecordHeading)));
    const uint32_t profileRow = load<uint32_t>(record + kRecordProfileRow);
    float sign = 1.0f;
    if (code == 1) {
        choose_selector(record, ai, entry, profileRow, 8, 2);
    } else if (code == 7) {
        choose_selector(record, ai, entry, profileRow, 2, 8);
        sign = -1.0f;
    } else if (code == 0 && load<int8_t>(entry + kEntryKind) == 0) {
        const int8_t kind = load<int8_t>(ai + kAiKind);
        if (kind == 2) {
            store<int8_t>(record + kRecordSelector, kSelectorTurning);
        } else if (kind == 8) {
            store<int8_t>(record + kRecordSelector, kSelectorTurning);
            sign = -1.0f;
        }
    }

    const int8_t selector = load<int8_t>(record + kRecordSelector);
    if (selector != kSelectorNone) {
        const uint32_t row = kSelectorTable + kSelectorRowSize * selector;
        const uint32_t column = speed_column(speedClass);
        turn(record, op_ftrc(sign * static_cast<float>(load<int32_t>(row + column))));
        store<uint32_t>(record + kRecordFlagA, load<uint32_t>(row + kSelectorFlagA));
        store<uint32_t>(record + kRecordFlagB, load<uint32_t>(row + kSelectorFlagB));
        if (load<int8_t>(record + kRecordSelector) == kSelectorTurning) {
            // Its extra turn comes from the next row (4), same column.
            const uint32_t extraRow = kSelectorTable + kSelectorRowSize * kSelectorExtraRow;
            store<uint32_t>(record + kRecordSelectorTurn,
                            op_ftrc(sign * static_cast<float>(load<int32_t>(extraRow + column))));
        }
        // Flag A survives only when the team kind allows it and the point along the heading (at the record's
        // radius from the ball) classifies inside the team's extents.
        if (load<uint32_t>(record + kRecordFlagA) != 0) {
            const uint8_t teamKind = load<uint8_t>(team + kTeamKind);
            if (teamKind == kTeamKindNoFlag3 || teamKind == kTeamKindNoFlag2) {
                store<uint32_t>(record + kRecordFlagA, 0);
            } else {
                const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
                call_game<void>(kPolarOffset, load<uint32_t>(record + kRecordHeading), frame[kProbeX], frame[kProbeZ],
                                load<float>(ball + kBallX), load<float>(ball + kBallZ),
                                load<float>(record + kRecordRadius));
                const uint32_t flag =
                    call_game<uint32_t>(kClassifyPoint, team, load<float>(frame[kProbeX]), load<float>(frame[kProbeZ]));
                if ((flag & kClassFlagInside) == 0) store<uint32_t>(record + kRecordFlagA, 0);
            }
        }
    }

    if (load<int8_t>(entry + kEntryKind) == 0) return;
    const auto ball_z = [&] {
        return load<float>(load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall) + kBallZ);
    };
    const auto heading = [&] { return load<uint16_t>(record + kRecordHeading); };
    if (ball_z() > kSideLine) {
        if (heading() == kQuarterLeft) turn(record, 1024);
        if (heading() == kQuarterRight) turn(record, 64512);
    } else if (-kSideLine > ball_z()) {
        if (heading() == kQuarterLeft) turn(record, 64512);
        if (heading() == kQuarterRight) turn(record, 1024);
    }
}

}  // namespace

// ball_motion_row_followup_update @0C0B34CC (record, player). Object kinds 30/44/48 and the near focus kind keep
// the heading; every path ends by rescaling the record and placing the two row points (record +200/+204 at the
// record's radius, entry +0/+4 at the entry's +8 copied from the record's +184) around the player.
void row_followup_update(uint32_t record, uint32_t player, ContextPointer context) {
    // The original saves MACL around its entry multiply.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t entry =
        record + kRecordEntries + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int8_t sideByte = load<int8_t>(player + kPlayerSide);
    // The side is kept as a byte on the stack and read back unsigned for the team lookup.
    const uint32_t sideIndex = static_cast<uint8_t>(sideByte);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * sideIndex);
    const uint32_t objects = load<uint32_t>(context.address + kCtxObjects);
    const uint32_t object = load<uint32_t>(objects + 4 * load<int16_t>(player + kPlayerState));
    const uint8_t objectKind = static_cast<uint8_t>(load<int8_t>(object + kObjectKind));

    if (objectKind == kObjectKindSpin) {
        turn_spin(record, ai);
    } else if (objectKind != kObjectKindsFixed[0] && objectKind != kObjectKindsFixed[1] &&
               objectKind != kObjectKindsFixed[2] &&
               load<uint8_t>(load<uint32_t>(context.address + kCtxFocus) + kFocusKind) != kFocusKindNear) {
        if (load<uint8_t>(entry + kEntryKind) == kEntryKindCoded)
            turn_coded(record, player, ai);
        else
            turn_by_profile(context, frame, record, player, ai, entry, team, sideByte);
    }

    call_game<void>(kScaleByHeading, record);
    store<uint32_t>(entry + kEntryReach, load<uint32_t>(record + kRecordReach));
    const auto point_around_player = [&](float radius) {
        call_game<void>(kPolarOffset, load<uint32_t>(record + kRecordHeading), frame[kPointX], frame[kPointZ],
                        load<float>(player + kPlayerX), load<float>(player + kPlayerZ), radius);
    };
    point_around_player(load<float>(record + kRecordRadius));
    store<uint32_t>(record + kRecordPointX, load<uint32_t>(frame[kPointX]));
    store<uint32_t>(record + kRecordPointZ, load<uint32_t>(frame[kPointZ]));
    point_around_player(load<float>(entry + kEntryReach));
    store<uint32_t>(entry + kEntryX, load<uint32_t>(frame[kPointX]));
    store<uint32_t>(entry + kEntryZ, load<uint32_t>(frame[kPointZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B34CC, ball_motion_row_followup_update, game::player::row_followup_update)
