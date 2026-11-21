// The choice of the current action code (the action record's byte +204) for the focus player of the match state in
// match mode 3: from the ball's last player, the kicker code, the options of both sides, the match clock and a few
// random rolls; the chosen code is then requested through the request routines or the per-code handler table.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kRandomAbs = 0x0C10AA1C;          // rand_float_abs() -> [0, 1)
constexpr uint32_t kPlaceAtAnchor = 0x0C068B74;      // ai_place_at_player_anchor(player, 0)
constexpr uint32_t kKickerCode = 0x0C0BB3DE;         // match_kicker_code(side) -> code or -1
constexpr uint32_t kKickerBusy = 0x0C0BB00E;         // sub_0c0bb00e(player) -> non-zero
constexpr uint32_t kSideCode = 0x0C0B6F9C;           // sub_0c0b6f9c(side) -> code or -1
constexpr uint32_t kFallbackCode = 0x0C0B9CB2;       // sub_0c0b9cb2() -> code
constexpr uint32_t kCodeAllowed = 0x0C0BB70C;        // sub_0c0bb70c(code) -> 1 when allowed
constexpr uint32_t kClassifyContact = 0x0C0BB166;    // player_classify_contact(player) -> u8 class
constexpr uint32_t kRequestTable = 0x0C0B5B98;       // player_request_table_action(code) -> non-zero when done
constexpr uint32_t kRequestWithMates = 0x0C0B5C7A;   // player_request_action_with_mates(code) -> non-zero
constexpr uint32_t kTryRequest29 = 0x0C0B6004;       // player_try_request_action_29(code) -> non-zero
constexpr uint32_t kTryRequest23 = 0x0C0B6196;       // player_try_request_action_23(code) -> non-zero
constexpr uint32_t kTryRequest30 = 0x0C0B5E24;       // player_try_request_action_30_31(code) -> non-zero
constexpr uint32_t kCodeHandlers = 0x0C139F74;       // handler(side, player, ai) per code 0..10

constexpr uint32_t kDecisionLatch = 0x0C2E6768;      // word: set once a decision was made this frame

// Match context and the records it points to.
constexpr uint32_t kCtxActionRecord = 28;            // pointer: record whose byte +204 is the current action code
constexpr uint32_t kActionCode = 204;                // u8
constexpr uint32_t kCtxBallObject = 296;             // pointer: object with x +1136, z +1144
constexpr uint32_t kOptionsMode = 9;                 // u8 of the options record
constexpr uint32_t kOptionsSide = 35;                // u8: a side index
constexpr uint32_t kOptionsEntries = 36, kOptionsEntryBytes = 36;  // one entry per side
constexpr uint32_t kEntryKind = 8;                   // s8
constexpr uint32_t kEntryLevel = 14;                 // u8
constexpr uint32_t kEntryFlag = 24;                  // u8
constexpr uint32_t kClockPhase = 16;                 // s16
constexpr uint32_t kClockElapsed = 48;               // word: frames
constexpr uint32_t kStateFocusPlayer = 176;          // word in the match state: player number
constexpr uint32_t kWorldLastPlayer = 14752;         // word in the world record: player number, -2 for none
constexpr uint32_t kTeamCount957 = 957;              // s8 in the team record

// Player and AI records.
constexpr uint32_t kPlayerTeam = 14;                 // s8
constexpr uint32_t kPlayerFlags83 = 83;              // u8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiOwnEntry = 12, kAiOtherEntry = 13;  // s8: options entries of the player's and the other side
constexpr uint32_t kAiDistance = 252;                // float
constexpr uint32_t kAiCounter = 258;                 // u16

constexpr int32_t kNone = -2, kNoCode = -1;
constexpr int32_t kCodeKickOff = 0, kCodeChance = 1, kCodeRun = 4, kCodeAllowedRun = 8, kCodeNear = 9;
constexpr int32_t kCodeFar = 10, kCodeLowRoll = 24, kCodeHighRoll = 25, kCodeContactB = 26, kCodeContactA = 28;
constexpr int32_t kCodeSeven = 7, kLastCode = 31, kLastHandler = 10;
const float kGoalMouthZ = 0x1.e47ae0p+1f;            // 3.785 (0x40723D70)
const float kGoalLineX = 0x1.a59998p+5f;             // 52.7 (0x4252CCCC)
const float kChanceBase = 0x1.999998p-3f;            // 0.2 (0x3E4CCCCC)
const float kChanceLate = 0x1.333332p-3f;            // 0.15 (0x3E199999)
constexpr float kRollScale = 100.0f;

}  // namespace

// Decides the action code of the match state's focus player (+176) for side `side`, once per frame (the latch
// 0C2E6768). With the ball's last player (world +14752) another than the focus player's own entry: 9 when the side's
// team count +957 is 2 or more or the ball object is in the goal mouth, else 9 or 10 by the options levels and the
// clock. Otherwise (and outside clock phase 9, which gives 0) the kicker code, or - when there is none - 24/25 by a
// roll of 0..99 (unless the kicker is busy without the side's entry allowing it), the side code (sub_0c0b6f9c), 25 in
// options mode 2, a clock-scaled chance of 1, 4 in options mode 1 when well ahead and close, or by the side's level
// 24, 25 or the fallback code, or a late-match chance of 4 or 8. A missing code or 4 may still become 8, the codes 7,
// 24 and 25 become 28 or 26 by the contact class, codes outside 0..31 are replaced by the fallback code, and the code
// is then requested (table, mates, 29, 23, 30/31, else the handler of codes 0..10 or a request of 25) and stored.
void team_choose_action_code(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // r8-r13, fr12-fr15, pr and 4 bytes of locals
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t sideIndex = side & 0xFF;
    const auto clock = [&] { return load<uint32_t>(context.address + kCtxClock); };
    const auto options = [&] { return load<uint32_t>(context.address + kCtxOptions); };
    const auto entryOf = [&](int32_t index) { return options() + kOptionsEntries + kOptionsEntryBytes * index; };
    const auto elapsed = [&] { return load<int32_t>(clock() + kClockElapsed); };
    // A chance falling with the elapsed time: base * (1 - elapsed / span) + offset.
    const auto lateChance = [&](float span, float offset) {
        const float roll = call_game<float>(kRandomAbs);
        const float remaining = -(static_cast<float>(elapsed()) / span) + 1.0f;
        return kChanceBase * remaining + offset > roll;
    };

    const int32_t roll = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * kRollScale));
    if (load<uint32_t>(kDecisionLatch) != 0) return;
    store<uint32_t>(kDecisionLatch, 1);
    if (load<int32_t>(ctx.state() + kStateFocusPlayer) < 0) return;

    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocusPlayer));
    const uint32_t ai = load<uint32_t>(focus + kPlayerAi);
    const int8_t ownEntry = load<int8_t>(ai + kAiOwnEntry);
    const int32_t ownLevel = load<uint8_t>(entryOf(ownEntry) + kEntryLevel);
    const int32_t otherLevel = load<uint8_t>(entryOf(load<int8_t>(ai + kAiOtherEntry)) + kEntryLevel);
    const int32_t levelLead = ownLevel - otherLevel;
    const float distance = load<float>(ai + kAiDistance);
    const int32_t lastPlayer = load<int32_t>(ctx.world() + kWorldLastPlayer);

    int32_t code;
    if (lastPlayer != kNone && lastPlayer != ownEntry) {
        const uint32_t ball = load<uint32_t>(context.address + kCtxBallObject);
        if (load<int8_t>(ctx.team(static_cast<int32_t>(sideIndex)) + kTeamCount957) >= 2) {
            code = kCodeNear;
        } else {
            call_game(kPlaceAtAnchor, focus, 0);
            if (kGoalMouthZ > std::fabs(load<float>(ball + kPlayerZ)) &&
                std::fabs(load<float>(ball + kPlayerX)) > kGoalLineX) {
                code = kCodeNear;
            } else if ((load<uint8_t>(focus + kPlayerFlags83) & 0x80) == 0 &&
                       (levelLead >= 0 || elapsed() >= 1800)) {
                code = kCodeNear;
            } else {
                code = kCodeFar;
            }
        }
    } else if (load<int16_t>(clock() + kClockPhase) == 9) {
        code = kCodeKickOff;
    } else {
        store<uint16_t>(ai + kAiCounter, static_cast<uint16_t>(load<uint16_t>(ai + kAiCounter) + 1));
        code = call_game<int32_t>(kKickerCode, side);
        if (code == kNoCode) {
            // 0: 24, 1: 25, 2: 24/25/fallback by the roll, 3: late chances.
            int32_t pick;
            const uint32_t sideEntry = entryOf(static_cast<int32_t>(sideIndex));
            if (load<int8_t>(sideEntry + kEntryFlag) == 0 && load<int8_t>(sideEntry + kEntryKind) != 37) {
                pick = roll >= 50 ? 0 : 1;
            } else if (call_game<int32_t>(kKickerBusy, focus) != 0) {
                pick = roll >= 50 ? 1 : 0;
            } else {
                code = call_game<int32_t>(kSideCode, side);
                pick = -1;
                if (code == kNoCode) {
                    if (load<uint8_t>(options() + kOptionsMode) == 2) {
                        code = kCodeHighRoll;
                    } else if (!(elapsed() >= 2400) && levelLead < 0 && 15.0f > distance &&
                               lateChance(2400.0f, kChanceBase)) {
                        code = kCodeChance;
                    } else if (load<uint8_t>(options() + kOptionsMode) == 1 && levelLead > 1 && 20.0f > distance) {
                        code = kCodeRun;
                    } else if (load<uint8_t>(entryOf(static_cast<int32_t>(sideIndex)) + kEntryLevel) == 1) {
                        pick = roll >= 25 ? 2 : 0;
                    } else {
                        pick = 3;
                    }
                }
            }
            if (pick == 0) {
                code = kCodeLowRoll;
            } else if (pick == 1) {
                code = kCodeHighRoll;
            } else if (pick == 2) {
                code = roll >= 50 ? call_game<int32_t>(kFallbackCode) : kCodeHighRoll;
            } else if (pick == 3) {
                if (!(elapsed() >= 1800) && levelLead > 1 && 20.0f > distance &&
                    load<uint8_t>(options() + kOptionsSide) != load<int8_t>(focus + kPlayerTeam)) {
                    if (lateChance(1800.0f, kChanceLate)) code = kCodeRun;
                    if (roll < 30 && call_game<int32_t>(kCodeAllowed, kCodeAllowedRun) == 1) code = kCodeAllowedRun;
                }
            }
        }
    }

    if ((code == kNoCode || code == kCodeRun) && 20.0f > distance && levelLead == 3 &&
        load<int8_t>(entryOf(load<int8_t>(ai + kAiOtherEntry)) + kEntryLevel) == 0 &&
        call_game<int32_t>(kCodeAllowed, kCodeAllowedRun) == 1 &&
        load<uint8_t>(entryOf(static_cast<int32_t>(sideIndex)) + kEntryFlag) == 1) {
        code = kCodeAllowedRun;
    }
    if (code == kCodeLowRoll || code == kCodeHighRoll || code == kCodeSeven) {
        if (static_cast<uint8_t>(call_game<int32_t>(kClassifyContact, focus)) == 1) {
            code = kCodeContactA;
        } else if (static_cast<uint8_t>(call_game<int32_t>(kClassifyContact, focus)) == 2) {
            code = kCodeContactB;
        }
    }
    if (!(code > kNoCode && code <= kLastCode)) code = call_game<int32_t>(kFallbackCode);

    if (call_game<int32_t>(kRequestTable, code) == 0 && call_game<int32_t>(kRequestWithMates, code) == 0 &&
        call_game<int32_t>(kTryRequest29, code) == 0 && call_game<int32_t>(kTryRequest23, code) == 0 &&
        call_game<int32_t>(kTryRequest30, code) == 0) {
        if (code < 0 || code > kLastHandler) {
            call_game(kRequestWithMates, kCodeHighRoll);
        } else {
            call_game(load<uint32_t>(kCodeHandlers + 4 * static_cast<uint32_t>(code)), side, focus, ai);
        }
    }
    store<uint8_t>(load<uint32_t>(context.address + kCtxActionRecord) + kActionCode, static_cast<uint8_t>(code));
}


// The other side's counterpart in the match-mode-3 routines: once per frame (the latch 0C2E676C) it hands the side
// to one of three deciders - sub_0c0b99a0 when the ball's last player (world +14752) is another than the focus
// player's own options entry, sub_0c0b7c16 in clock phase 9, else sub_0c0b788c. The deciders are tail calls and see
// the last player and the focus player's AI record in the second and third argument registers, as the original
// leaves them.
void team_dispatch_focus_decision(uint32_t side, ContextPointer context) {
    constexpr uint32_t kDispatchLatch = 0x0C2E676C;  // word: set once the dispatch ran this frame
    constexpr uint32_t kDecideOtherBall = 0x0C0B99A0;
    constexpr uint32_t kDecidePhase9 = 0x0C0B7C16;
    constexpr uint32_t kDecideOwnBall = 0x0C0B788C;
    const MatchContext ctx(context);
    if (load<uint32_t>(kDispatchLatch) != 0) return;
    store<uint32_t>(kDispatchLatch, 1);
    const uint32_t focusAi = load<uint32_t>(ctx.player(load<int32_t>(ctx.state() + kStateFocusPlayer)) + kPlayerAi);
    const int32_t lastPlayer = load<int32_t>(ctx.world() + kWorldLastPlayer);
    uint32_t decider;
    if (lastPlayer != kNone && lastPlayer != load<int8_t>(focusAi + kAiOwnEntry)) {
        decider = kDecideOtherBall;
    } else if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == 9) {
        decider = kDecidePhase9;
    } else {
        decider = kDecideOwnBall;
    }
    tail_call_game(decider, side, lastPlayer, focusAi);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B73EC, team_choose_action_code, game::player::team_choose_action_code)
VS2_GAME_FUNCTION(0x0C0B7D8E, team_dispatch_focus_decision, game::player::team_dispatch_focus_decision)
