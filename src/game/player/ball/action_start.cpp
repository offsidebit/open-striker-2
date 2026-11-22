// Starts action type 2 on a ball action record for a player: picks the record's entry 2, refreshes the side codes,
// stores the player's heading and the predicted ball position, and evaluates three quadratic curves of the entry's
// parameter from the curve table the record points to. The context (r14) is the match context; field meanings
// beyond what the code shows are not established. The file also holds a variant of the start (turned heading, polar
// predicted point) and the update of the record's heading.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetActionState = 0x0C0AD808;   // ball_start_action_generic(record, player, mode): the generic action start
constexpr uint32_t kAngleAbsDiff = 0x0C0F0FF4;     // player_angle_abs_diff(focus)
constexpr uint32_t kTryPass = 0x0C0F1054;          // team_update_aim_point(focus)
constexpr uint32_t kBeginRecord = 0x0C0B06EC;      // ai_begin_record_for_source(record, player)
constexpr uint32_t kStorePredicted = 0x0C0B0C74;   // ball_store_predicted_pos(record, heading, t, x, z)

constexpr uint32_t kCurveTable = 0x0C136564;       // the curve coefficients used by action type 2

constexpr uint32_t kContextFocus = 24;      // word: the focus record (x +28, z +32)
constexpr uint32_t kContextTeams = 76;      // words: team records
constexpr uint32_t kFocusX = 28, kFocusZ = 32;
constexpr uint32_t kTeamSideCode = 796;     // s8 in a team record

// Fields of the action record.
constexpr uint32_t kRecordEntries = 0;      // 44-byte entries, indexed by +132
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kRecordEntryIndex = 132; // u8
constexpr uint32_t kRecordCurves = 136;     // word: curve table
constexpr uint32_t kRecordValueA = 140;     // float: curve 0 (clamped to the table's +64)
constexpr uint32_t kRecordFrames = 144;     // word: curve 1 truncated (clamped to the table's +60)
constexpr uint32_t kRecordHeading = 148;    // word: the player's heading
constexpr uint32_t kRecordValueB = 152;     // float: curve 2
constexpr uint32_t kRecordValueC = 156;     // float, cleared
constexpr uint32_t kRecordMode = 173;       // u8: the mode passed in
constexpr uint32_t kRecordValueD = 208;     // float: curve 3
constexpr uint32_t kEntryKind = 37;         // byte
constexpr uint32_t kEntrySideCode = 39;     // byte
constexpr uint32_t kEntryParameter = 8;     // float: the curve parameter

// Fields of the curve table.
constexpr uint32_t kCurveA = 0;             // three floats: a * t^2 + b * t + c (as the original groups it)
constexpr uint32_t kLineFrames = 12;        // two floats: a * t + b, truncated
constexpr uint32_t kLineB = 20;             // two floats: a * t + b
constexpr uint32_t kCurveD = 48;            // three floats, like kCurveA
constexpr uint32_t kMaxFrames = 60;         // word
constexpr uint32_t kMaxValueA = 64;         // float

constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerState = 68;       // s16
constexpr uint32_t kPlayerTeamIndex = 14;   // s8

// t * (a * t) + b * t + c, rounded after each step exactly as the original's fmul/fmac/fadd sequence.
float quadratic(uint32_t coefficients, float t) {
    const float a_t = load<float>(coefficients) * t;
    const float b_t = load<float>(coefficients + 4) * t;
    return (t * a_t + b_t) + load<float>(coefficients + 8);
}

}  // namespace

// ball_start_action_type2 @0C0AFEDA: stores `mode` (+173) and entry index 2. A player in state 418 goes through the generic
// ball_start_action_generic(record, player, mode) instead (a tail call). Otherwise the record gets the curve table, entry 2 kind
// 10, the side codes are refreshed, the entry takes the team's side code and parameter 9, the record the player's
// heading (and, in mode 2, the record is bound to the player). After the predicted position at the focus point
// the curves give +208, +140, +144 (frames) and +152; +156 is cleared; +144 and +140 are clamped to the table's
// limits.
void start_ball_action(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context) {
    constexpr int16_t kStateGeneric = 418;
    constexpr uint8_t kEntryActive = 2;
    constexpr uint8_t kKindAction = 10;
    constexpr float kParameter = 9.0f;
    constexpr uint8_t kModeBind = 2;

    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(mode));
    store<uint8_t>(record + kRecordEntryIndex, kEntryActive);
    {
        // The original saves MACL (its own entry multiply must not leak) and restores it before either exit.
        const SavedMacl saved_macl;
        // Three saved registers, the return address, MACL and the word holding the team record.
        GuestFrame frame(24);
        const uint32_t entry = record + kRecordEntries +
                               multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
        if (load<int16_t>(player + kPlayerState) != kStateGeneric) {
            const int32_t team_index = load<int8_t>(player + kPlayerTeamIndex);
            store<uint32_t>(frame[0],
                            load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index)));
            store<uint32_t>(record + kRecordCurves, kCurveTable);
            store<uint8_t>(entry + kEntryKind, kKindAction);
            call_game<void>(kAngleAbsDiff, load<uint32_t>(context.address + kContextFocus));
            call_game<void>(kTryPass, load<uint32_t>(context.address + kContextFocus));
            store<int8_t>(entry + kEntrySideCode, load<int8_t>(load<uint32_t>(frame[0]) + kTeamSideCode));
            store<float>(entry + kEntryParameter, kParameter);
            store<uint32_t>(record + kRecordHeading, load<uint32_t>(player + kPlayerHeading));
            if (load<uint8_t>(record + kRecordMode) == kModeBind) call_game<void>(kBeginRecord, record, player);

            const uint32_t focus = load<uint32_t>(context.address + kContextFocus);
            store<uint32_t>(frame[0], focus);
            call_game<void>(kStorePredicted, record, load<uint32_t>(record + kRecordHeading),
                            load<float>(entry + kEntryParameter), load<float>(focus + kFocusX),
                            load<float>(focus + kFocusZ));

            const auto curves = [&]() { return load<uint32_t>(record + kRecordCurves); };
            const auto parameter = [&]() { return load<float>(entry + kEntryParameter); };
            store<float>(record + kRecordValueD, quadratic(curves() + kCurveD, parameter()));
            store<float>(record + kRecordValueA, quadratic(curves() + kCurveA, parameter()));
            {
                const uint32_t line = curves() + kLineFrames;
                const float t = parameter();
                store<uint32_t>(record + kRecordFrames, op_ftrc(t * load<float>(line) + load<float>(line + 4)));
            }
            {
                const uint32_t line = curves() + kLineB;
                const float t = parameter();
                store<float>(record + kRecordValueB, t * load<float>(line) + load<float>(line + 4));
            }
            store<float>(record + kRecordValueC, 0.0f);
            if (load<int32_t>(record + kRecordFrames) > load<int32_t>(curves() + kMaxFrames))
                store<int32_t>(record + kRecordFrames, load<int32_t>(curves() + kMaxFrames));
            if (load<float>(record + kRecordValueA) > load<float>(curves() + kMaxValueA))
                store<float>(record + kRecordValueA, load<float>(curves() + kMaxValueA));
            return;
        }
    }
    tail_call_game<void>(kSetActionState, record, player, static_cast<uint32_t>(load<uint8_t>(record + kRecordMode)));
}

namespace {

constexpr uint32_t kRangeCheck = 0x0C0F1404;       // player_action_range_check(focus)
constexpr uint32_t kPolarPoint = 0x0C0B0CE4;       // player_polar_point_around_world_ref(record, heading, t)
constexpr uint32_t kCurveTableB = 0x0C135AE4;      // the curve coefficients of this variant
constexpr uint32_t kContextObjects = 56;           // word: object record per object id
constexpr uint32_t kObjectKind = 17;               // u8: kind 43 keeps the turned heading in mode 2

}  // namespace

// ball_start_action_turned @0C0B039C: the variant of start_ball_action above used by the AI updates (0C06B2D2, 0C06BC10, ...).
// A player in state 442 goes through sub_0c0ad808. Otherwise the entry gets kind 0, the team's side code and
// parameter 15, and the heading is the player's turned by 910 units - backwards when the focus point's x * z is
// negative; in mode 2 it is the player's own heading unless his object kind is 43, and the record is bound to the
// player. The predicted point comes from player_polar_point_around_world_ref; the curves are evaluated as above.
void start_ball_action_turned(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context) {
    constexpr int16_t kStateGeneric = 442;
    constexpr uint8_t kEntryActive = 2;
    constexpr float kParameter = 15.0f;
    constexpr uint8_t kModeBind = 2;
    constexpr uint8_t kKindKeepsTurn = 43;
    constexpr uint32_t kTurnForward = 910, kTurnBackward = 64626;   // +-910 units as 16-bit angles

    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(mode));
    store<uint8_t>(record + kRecordEntryIndex, kEntryActive);
    {
        // The original saves MACL around its entry multiply and restores it before either exit.
        const SavedMacl saved_macl;
        // Three saved registers, the return address, MACL and two local words: the team and the object record.
        GuestFrame frame(28);
        const uint32_t entry = record + kRecordEntries +
                               multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
        if (load<int16_t>(player + kPlayerState) != kStateGeneric) {
            const int32_t team_index = load<int8_t>(player + kPlayerTeamIndex);
            store<uint32_t>(frame[0],
                            load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index)));
            const int32_t object_id = load<int16_t>(player + kPlayerState);   // the s16 at +68 is an object id
            store<uint32_t>(frame[4], load<uint32_t>(load<uint32_t>(context.address + kContextObjects) +
                                                     4 * static_cast<uint32_t>(object_id)));
            store<uint32_t>(record + kRecordCurves, kCurveTableB);
            call_game<void>(kRangeCheck, load<uint32_t>(context.address + kContextFocus));
            store<uint8_t>(entry + kEntryKind, 0);
            store<int8_t>(entry + kEntrySideCode, load<int8_t>(load<uint32_t>(frame[0]) + kTeamSideCode));
            store<float>(entry + kEntryParameter, kParameter);

            const uint32_t focus = load<uint32_t>(context.address + kContextFocus);
            const bool backward = 0.0f > load<float>(focus + kFocusX) * load<float>(focus + kFocusZ);
            const uint32_t turn = backward ? kTurnBackward : kTurnForward;
            store<uint32_t>(record + kRecordHeading, (load<uint32_t>(player + kPlayerHeading) + turn) & 0xFFFF);
            if (load<uint8_t>(record + kRecordMode) == kModeBind) {
                if (load<uint8_t>(load<uint32_t>(frame[4]) + kObjectKind) != kKindKeepsTurn)
                    store<uint32_t>(record + kRecordHeading, load<uint32_t>(player + kPlayerHeading));
                call_game<void>(kBeginRecord, record, player);
            }
            call_game<void>(kPolarPoint, record, load<uint32_t>(record + kRecordHeading),
                            load<float>(entry + kEntryParameter));

            const auto curves = [&]() { return load<uint32_t>(record + kRecordCurves); };
            const auto parameter = [&]() { return load<float>(entry + kEntryParameter); };
            store<float>(record + kRecordValueD, quadratic(curves() + kCurveD, parameter()));
            store<float>(record + kRecordValueA, quadratic(curves() + kCurveA, parameter()));
            {
                const uint32_t line = curves() + kLineFrames;
                const float t = parameter();
                store<uint32_t>(record + kRecordFrames, op_ftrc(t * load<float>(line) + load<float>(line + 4)));
            }
            {
                const uint32_t line = curves() + kLineB;
                const float t = parameter();
                store<float>(record + kRecordValueB, t * load<float>(line) + load<float>(line + 4));
            }
            store<float>(record + kRecordValueC, 0.0f);
            if (load<int32_t>(record + kRecordFrames) > load<int32_t>(curves() + kMaxFrames))
                store<int32_t>(record + kRecordFrames, load<int32_t>(curves() + kMaxFrames));
            if (load<float>(record + kRecordValueA) > load<float>(curves() + kMaxValueA))
                store<float>(record + kRecordValueA, load<float>(curves() + kMaxValueA));
            return;
        }
    }
    tail_call_game<void>(kSetActionState, record, player, static_cast<uint32_t>(load<uint8_t>(record + kRecordMode)));
}

namespace {

constexpr uint32_t kShotAngle = 0x0C0AE7F8;        // ai_place_heading_target(record, player)
constexpr uint32_t kContextAngle = 0;              // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;              // word: world record, the ball record at +14488
constexpr uint32_t kContextGoals = 84;             // one record per side; word +116 a heading
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kGoalHeading = 116;
constexpr uint32_t kFocusFrozen = 10;              // s8 of the focus record: non-zero keeps the stored heading
constexpr uint32_t kObjectTurn = 136;              // word of the object record: a turn, mirrored by player flag 2

constexpr uint32_t kPlayerNumber = 13;             // s8
constexpr uint32_t kPlayerFlags = 24;              // word: bit 1 mirrors the object's turn
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiHeading = 52;                // AI record: word
constexpr uint32_t kAiAimBase = 684;               // AI record: s16
constexpr uint32_t kAiSwing = 692;                 // AI record: word, signed
constexpr uint32_t kAiStateHeading = 660;          // AI record: word
constexpr uint32_t kRecordRestHeading = 224;       // u16 of the action record

constexpr uint32_t kEntryPointA = 12, kEntryPointB = 20;   // per-side entry floats (x, z)
constexpr uint8_t kKindAimPoint = 6;
constexpr uint8_t kObjectKindGoalA = 82, kObjectKindGoalB = 83, kObjectKindShot = 39;
constexpr int16_t kObjectState418 = 418;
constexpr uint32_t kOctantMask = 0xFFFFE000;       // headings snap to eighths of a turn
constexpr uint32_t kHalfOctant = 4096;
constexpr uint32_t kSwingThreshold = 4095;
constexpr uint32_t kSwingPositive = 53249, kSwingNegative = 12287;

// Rounds a heading word to the nearest eighth of a turn (half away from zero, as the original's sign trick does).
uint32_t snap_to_octant(uint32_t heading) {
    const int32_t half = static_cast<int32_t>(heading) >= 0 ? static_cast<int32_t>(kHalfOctant)
                                                            : -static_cast<int32_t>(kHalfOctant);
    return (static_cast<uint32_t>(half) + heading) & kOctantMask;
}

}  // namespace

// ball_action_heading @0C0B0D3A: sets the action record's heading (+148). The cases, in the original's order: the active
// entry's kind 6 aims from the ball to the side entry's point A; object kinds 82/83 take the side's goal heading;
// kind 39 runs sub_0c0ae7f8 and aims from the ball to point B; object state 418 takes the AI's +660; an AI player
// without a frozen focus takes the AI heading (+52). Otherwise the rest heading (+224) is taken and, unless the
// focus is frozen, snapped to an eighth of a turn - after adding the object's turn to the AI aim base and the swing
// with an extra quarter-ish turn (53249 / 12287 by the swing's sign) when the swing exceeds 4095.
void ball_action_heading(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    // The original saves MACL around its multiplies and restores it on exit.
    const SavedMacl saved_macl;
    // Two saved registers, the return address, MACL and four local words (scratch copies of the pointers below).
    GuestFrame frame(32);

    const uint32_t entry =
        record + kRecordEntries + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t objectId = load<int16_t>(player + kPlayerState);   // the s16 at +68 is an object id
    const uint32_t object =
        load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * static_cast<uint32_t>(objectId));
    const uint8_t objectKind = load<uint8_t>(object + kObjectKind);

    // The heading from the ball to the float pair at `point` of this side's entry.
    const auto aim_from_ball = [&](uint32_t point, uint32_t sideSlot, uint32_t worldSlot, uint32_t ballSlot) {
        const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
        const int32_t side = load<int8_t>(player + kPlayerTeamIndex);
        const uint32_t sideEntry =
            record + static_cast<uint32_t>(multiply_s16(kEntrySize, static_cast<uint32_t>(side)));
        store<uint32_t>(sideSlot, sideEntry);
        const uint32_t world = load<uint32_t>(ctx + kContextWorld);
        store<uint32_t>(worldSlot, world);
        const uint32_t ball = load<uint32_t>(world + kWorldBall);
        store<uint32_t>(ballSlot, ball);
        const float dz = load<float>(sideEntry + point + 4) - load<float>(ball + kBallZ);
        const float dx = load<float>(sideEntry + point) - load<float>(ball + kBallX);
        const int16_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
        store<uint32_t>(record + kRecordHeading, static_cast<uint16_t>(angle));
    };

    if (load<uint8_t>(entry + kEntryKind) == kKindAimPoint) {
        aim_from_ball(kEntryPointA, frame[4], frame[12], frame[0]);
        return;
    }
    if (objectKind == kObjectKindGoalA || objectKind == kObjectKindGoalB) {
        const int32_t side = load<int8_t>(player + kPlayerTeamIndex);
        const uint32_t goal = load<uint32_t>(ctx + kContextGoals + 4 * static_cast<uint32_t>(side));
        store<uint32_t>(record + kRecordHeading, load<uint32_t>(goal + kGoalHeading));
        return;
    }
    if (load<uint8_t>(object + kObjectKind) == kObjectKindShot) {
        call_game<void>(kShotAngle, record, player);
        aim_from_ball(kEntryPointB, frame[0], frame[8], frame[4]);
        return;
    }
    if (load<int16_t>(player + kPlayerState) == kObjectState418) {
        store<uint32_t>(record + kRecordHeading, load<uint32_t>(ai + kAiStateHeading));
        return;
    }
    if (load<int8_t>(player + kPlayerNumber) == 0 &&
        load<int8_t>(load<uint32_t>(ctx + kContextFocus) + kFocusFrozen) == 0) {
        store<uint32_t>(record + kRecordHeading, load<uint32_t>(ai + kAiHeading));
        return;
    }

    store<uint32_t>(record + kRecordHeading, load<uint16_t>(record + kRecordRestHeading));
    if (load<int8_t>(load<uint32_t>(ctx + kContextFocus) + kFocusFrozen) != 0) return;
    const int32_t swing = load<int32_t>(ai + kAiSwing);
    const uint32_t swingSize = static_cast<uint16_t>(swing >= 0 ? swing : -swing);
    if (!(static_cast<int32_t>(swingSize) > static_cast<int32_t>(kSwingThreshold))) {
        store<uint32_t>(record + kRecordHeading, snap_to_octant(load<uint32_t>(record + kRecordHeading)));
        return;
    }

    uint32_t turn = load<uint32_t>(object + kObjectTurn);
    if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) turn = 0 - turn;
    const int32_t base = load<int16_t>(ai + kAiAimBase);
    store<uint32_t>(record + kRecordHeading, (turn + static_cast<uint32_t>(base)) & 0xFFFF);
    store<uint32_t>(record + kRecordHeading, snap_to_octant(load<uint32_t>(record + kRecordHeading)));
    const int32_t snapped = load<int16_t>(record + kRecordHeading);
    store<uint32_t>(record + kRecordHeading, (static_cast<uint32_t>(snapped) + static_cast<uint32_t>(swing)) & 0xFFFF);
    const int32_t swingSign = swing >= 0 ? static_cast<int32_t>(static_cast<uint16_t>(swing))
                                         : -static_cast<int32_t>(static_cast<uint16_t>(-swing));
    const uint32_t extra = swingSign > 0 ? kSwingPositive : kSwingNegative;
    const int32_t current = load<int16_t>(record + kRecordHeading);
    store<uint32_t>(record + kRecordHeading, (static_cast<uint32_t>(current) + extra) & 0xFFFF);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AFEDA, ball_start_action_type2, game::player::start_ball_action)
VS2_GAME_FUNCTION(0x0C0B039C, ball_start_action_turned, game::player::start_ball_action_turned)
VS2_GAME_FUNCTION(0x0C0B0D3A, ball_action_heading, game::player::ball_action_heading)
