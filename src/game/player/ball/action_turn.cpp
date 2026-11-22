// A start of a ball action record for a player (the kind-38 close of player_reset_to_default uses it): entry 2 of
// the record gets parameter 8, the record the fixed curve table 0x0C135AE4 and the focus heading
// (player_clamp_angle_idx), and the curves of the table give the record's values as in ball_start_action_type2.
// Its own part is the turn value (+156): the AI's aim heading against the player's heading, scaled by the team's
// flag for the player's z side (+58 for positive z, +59 otherwise), the turn's sign and the player's entry code -
// or, when the AI does not aim, the focus heading against the player's. The polar placement is then redone with
// the heading turned by that value times a fourth curve. The context (r14) is the match context; field meanings
// beyond what the code shows are not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFocusHeading = 0x0C0F23BA;     // player_clamp_angle_idx(focus) -> heading
constexpr uint32_t kPolarPoint = 0x0C0B0CE4;       // player_polar_point_around_world_ref(record, heading, radius)
constexpr uint32_t kSetActionState = 0x0C0AD808;   // ball_start_action_generic(record, player, mode): the generic action start
constexpr uint32_t kNearestMate = 0x0C0E1BA8;      // team_find_nearest_excl2(team, a, b, flag, x, z) -> index
constexpr uint32_t kBeginRecord = 0x0C0B06EC;      // ai_begin_record_for_source(record, player)
constexpr uint32_t kEntryCodeBlocked = 0x0C0B1088; // ai_entry_code_blocked(player) -> 0 or 1

constexpr uint32_t kCurveTable = 0x0C135AE4;       // the curve coefficients of this start

constexpr uint32_t kContextFocus = 24;      // word: the focus record (s16 heading at +62)
constexpr uint32_t kContextObjects = 56;    // object record per object index
constexpr uint32_t kContextTeams = 76;      // team record per team slot
constexpr uint32_t kFocusHeadingWord = 62;  // s16

constexpr uint32_t kTeamFlagPositiveZ = 58; // s8: used while the player's z is positive
constexpr uint32_t kTeamFlagOtherZ = 59;    // s8: used otherwise
constexpr uint32_t kTeamMateA = 792, kTeamMateB = 796;   // words passed to the nearest-mate search
constexpr uint32_t kTeamSideCode = 796;     // s8 (low byte of +796)

// Fields of the action record.
constexpr uint32_t kRecordEntries = 0;      // 44-byte entries, indexed by +132
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kRecordEntryIndex = 132; // u8
constexpr uint32_t kRecordCurves = 136;     // word: curve table
constexpr uint32_t kRecordValueA = 140;     // float: curve 0 (clamped to the table's +64)
constexpr uint32_t kRecordFrames = 144;     // word: curve 1 truncated (clamped to the table's +60)
constexpr uint32_t kRecordHeading = 148;    // word: the focus heading
constexpr uint32_t kRecordValueB = 152;     // float: curve 2
constexpr uint32_t kRecordTurn = 156;       // float: the turn value
constexpr uint32_t kRecordMode = 173;       // u8: the mode passed in
constexpr uint32_t kRecordValueD = 208;     // float: curve 3
constexpr uint32_t kEntryX = 0, kEntryZ = 4;   // floats
constexpr uint32_t kEntryParameter = 8;     // float: the curve parameter
constexpr uint32_t kEntryKind = 37;         // byte
constexpr uint32_t kEntrySideCode = 39;     // s8: -2 asks for the nearest mate

// Fields of the curve table.
constexpr uint32_t kCurveA = 0;             // three floats: t * (a * t) + b * t + c
constexpr uint32_t kLineFrames = 12;        // two floats: a * t + b, truncated
constexpr uint32_t kLineB = 20;             // two floats: a * t + b
constexpr uint32_t kCurveTurn = 36;         // three floats, like kCurveA: scales the turn value
constexpr uint32_t kCurveD = 48;            // three floats, like kCurveA
constexpr uint32_t kMaxFrames = 60;         // word
constexpr uint32_t kMaxValueA = 64;         // float

constexpr uint32_t kPlayerTeamSlot = 14;    // s8
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerObjectIndex = 68; // s16
constexpr uint32_t kPlayerZ = 1144;         // float
constexpr uint32_t kPlayerAi = 3328;        // word: AI record
constexpr uint32_t kAiHeading = 52;         // word: the AI's aim heading
constexpr uint32_t kAiAims = 65;            // s8: non-zero when the AI aims
constexpr uint32_t kObjectKind = 17;        // u8 of an object record

constexpr uint8_t kEntryActive = 2;
constexpr float kParameter = 8.0f;
constexpr uint8_t kModeBind = 2;
constexpr uint8_t kKindPlain = 38;          // objects of this kind keep a zero turn
constexpr int8_t kNoSideCode = -2;
constexpr uint32_t kHalfTurn = 32768;
constexpr int32_t kTurnLimit = 16383;
constexpr float kTurnUnits = 3640.0f;       // binary angle units per turn unit
constexpr float kFocusTurnScale = 0x1.CCCCCCp+1f;   // 3.5999999 (0x40666666)
constexpr float kStrongScale = 0x1.666666p+1f;      // 2.8 (0x40333333)
constexpr float kMildScale = 0x1.CCCCCCp+0f;        // 1.8 (0x3FE66666)

// t * (a * t) + b * t + c, rounded after each step exactly as the original's fmul/fmac/fadd sequence.
float quadratic(uint32_t coefficients, float t) {
    const float a_t = load<float>(coefficients) * t;
    const float b_t = load<float>(coefficients + 4) * t;
    return (t * a_t + b_t) + load<float>(coefficients + 8);
}

// a * t + b.
float linear(uint32_t coefficients, float t) {
    return t * load<float>(coefficients) + load<float>(coefficients + 4);
}

// The scale of the turn value from the team's z-side flag, the turn's sign and the player's entry code
// (ai_entry_code_blocked, asked once more when the first test fails).
float turn_scale(uint32_t player, int32_t turn, bool sideFlag) {
    const float firstScale = sideFlag ? kStrongScale : kMildScale;
    const float secondScale = sideFlag ? kMildScale : kStrongScale;
    if ((call_game<uint32_t>(kEntryCodeBlocked, player) & 0xFF) == 0 && turn < 0) return firstScale;
    if ((call_game<uint32_t>(kEntryCodeBlocked, player) & 0xFF) == 1 && turn >= 0) return secondScale;
    return 1.0f;
}

}  // namespace

// ball_start_action_with_turn @0C0B0094: starts the action on `record` for `player` in `mode` (see the file comment). In mode 2
// an object that is not of kind 38 also goes through the generic sub_0c0ad808, the entry's side code -2 is replaced
// by the nearest mate, and the record is bound to the player.
void start_ball_action_with_turn(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context) {
    const uint32_t ctx = context.address;
    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(mode));
    store<uint8_t>(record + kRecordEntryIndex, kEntryActive);
    // The original saves MACL (its entry multiply must not leak) and restores it on exit.
    const SavedMacl savedMacl;
    // Five saved registers, a saved float, the return address and MACL.
    GuestFrame frame(32);

    const uint32_t entry =
        record + kRecordEntries + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
    const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
    const int32_t objectIndex = load<int16_t>(player + kPlayerObjectIndex);
    const uint32_t object =
        load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * static_cast<uint32_t>(objectIndex));
    store<uint32_t>(record + kRecordCurves, kCurveTable);
    store<uint8_t>(entry + kEntryKind, 0);
    store<int8_t>(entry + kEntrySideCode, load<int8_t>(team + kTeamSideCode));
    store<float>(entry + kEntryParameter, kParameter);
    const uint32_t heading = call_game<uint32_t>(kFocusHeading, load<uint32_t>(ctx + kContextFocus));
    store<uint32_t>(record + kRecordHeading, heading & 0xFFFF);
    call_game<void>(kPolarPoint, record, load<uint32_t>(record + kRecordHeading), load<float>(entry + kEntryParameter));

    if (load<uint8_t>(record + kRecordMode) == kModeBind) {
        if (load<uint8_t>(object + kObjectKind) != kKindPlain) {
            const uint32_t modeAgain = load<uint8_t>(record + kRecordMode);
            call_game<void>(kSetActionState, record, player, modeAgain);
            if (load<int8_t>(entry + kEntrySideCode) == kNoSideCode) {
                const int32_t mate = call_game<int32_t>(
                    kNearestMate, static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)),
                    load<uint32_t>(team + kTeamMateA), load<uint32_t>(team + kTeamMateB), 1u,
                    load<float>(entry + kEntryX), load<float>(entry + kEntryZ));
                store<uint8_t>(entry + kEntrySideCode, static_cast<uint8_t>(mate));
            }
        }
        call_game<void>(kBeginRecord, record, player);
    }

    const float t = load<float>(entry + kEntryParameter);
    store<float>(record + kRecordValueD, quadratic(load<uint32_t>(record + kRecordCurves) + kCurveD, t));
    store<float>(record + kRecordValueA, quadratic(load<uint32_t>(record + kRecordCurves) + kCurveA, t));
    store<uint32_t>(record + kRecordFrames,
                    op_ftrc(linear(load<uint32_t>(record + kRecordCurves) + kLineFrames, t)));
    store<float>(record + kRecordValueB, linear(load<uint32_t>(record + kRecordCurves) + kLineB, t));

    // The turn value.
    float turnValue = 0.0f;
    if (load<uint8_t>(record + kRecordMode) == kModeBind && load<uint8_t>(object + kObjectKind) != kKindPlain) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        if (load<int8_t>(ai + kAiAims) == 0) {
            const int32_t focusHeading = load<int16_t>(load<uint32_t>(ctx + kContextFocus) + kFocusHeadingWord);
            const int16_t turn = static_cast<int16_t>(load<uint32_t>(player + kPlayerHeading) -
                                                      static_cast<uint32_t>(focusHeading));
            turnValue = -((static_cast<float>(turn) / kTurnUnits) * kFocusTurnScale);
        } else {
            const float z = load<float>(player + kPlayerZ);
            uint32_t aim;
            if (0.0f > z) {
                aim = (load<uint32_t>(ai + kAiHeading) + kHalfTurn) & 0xFFFF;
            } else {
                aim = load<uint32_t>(ai + kAiHeading);
            }
            int32_t turn = static_cast<int16_t>(aim - load<uint32_t>(player + kPlayerHeading));
            if (!(turn >= -kTurnLimit)) {
                turn = -kTurnLimit;
            } else if (turn > kTurnLimit) {
                turn = kTurnLimit;
            }
            const float scaled = static_cast<float>(turn) / kTurnUnits;
            const uint32_t sideTeam =
                load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)));
            const bool sideFlag = load<int8_t>(sideTeam + (z > 0.0f ? kTeamFlagPositiveZ : kTeamFlagOtherZ)) != 0;
            turnValue = scaled * turn_scale(player, turn, sideFlag);
        }
    }
    store<float>(record + kRecordTurn, turnValue);

    // The polar placement again, its heading turned by the turn value times the turn curve.
    const float t2 = load<float>(entry + kEntryParameter);
    const float curve = quadratic(load<uint32_t>(record + kRecordCurves) + kCurveTurn, t2);
    const float turned = load<float>(record + kRecordTurn) * curve;
    const uint32_t turnedHeading = (op_ftrc(turned) + load<uint32_t>(record + kRecordHeading)) & 0xFFFF;
    call_game<void>(kPolarPoint, record, turnedHeading, t2);

    const uint32_t curves = load<uint32_t>(record + kRecordCurves);
    if (load<int32_t>(record + kRecordFrames) > load<int32_t>(curves + kMaxFrames)) {
        store<uint32_t>(record + kRecordFrames, load<uint32_t>(load<uint32_t>(record + kRecordCurves) + kMaxFrames));
    }
    if (load<float>(record + kRecordValueA) > load<float>(load<uint32_t>(record + kRecordCurves) + kMaxValueA)) {
        store<float>(record + kRecordValueA, load<float>(load<uint32_t>(record + kRecordCurves) + kMaxValueA));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0094, ball_start_action_with_turn, game::player::start_ball_action_with_turn)
