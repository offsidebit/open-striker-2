// The per-frame AI tick of one player (0C0E66DC) and the two action-request updates it runs on the AI record's
// request byte pair at +0x3C4 (0C0BC446, 0C0BC5C6).
//
// The request pair is two bytes: +0 the request of this frame (cleared at the start of the frame, 7 = "handled",
// 1..5 and 8 are requests the second update serves), +1 the request of the previous frame.
#include "abi.h"
#include "guest.h"
#include "player/ai/records.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

using layout::kCanMove;
using layout::kMoveTo;
using layout::kSetTargetPos;
using layout::PlayerRecord;
using layout::TeamRecord;

constexpr uint32_t kAiRequest = 0x3C4;  // AI record: the request byte pair
constexpr uint8_t kRequestHandled = 7;

constexpr uint32_t kAiBusy = 0x08;      // AI record word: nonzero while a sequence runs (the move test is skipped)
constexpr uint32_t kAiValue = 0x84;     // AI record word: "value" handed to the target setter / move routine

// The match context's per-side controller records (inline array at +0x54).
uint32_t side_controller(ContextPointer context, int32_t side) {
    return load<uint32_t>(context.address + layout::kCtxControllers + 4 * side);
}

// --- 0C0BC446 -------------------------------------------------------------------------------------------------

constexpr uint32_t kDispatchAction = 0x0C09CF2C;   // player_dispatch_action(controller)
constexpr uint32_t kHoldZ = 0x0C0E5108;            // float(player): second coordinate of the hold point
constexpr uint32_t kHoldX = 0x0C0E50E2;            // float(player): first coordinate of the hold point
constexpr uint32_t kRequestStateA = 0x0C0BCEC4;    // may_take_ball(request, player) -> nonzero when served
constexpr uint32_t kRequestStateB = 0x0C0BCE64;    // player_anim_check(request, player) -> nonzero when served
constexpr uint32_t kDefaultStepA = 0x0C0DE800;     // default step when the team's list flag is 0
constexpr uint32_t kDefaultStepB = 0x0C0DAE5C;     // default step otherwise

// Shifts the request pair (this frame's request becomes the previous one, the new one is 0), lets the controller
// dispatch when the player may move, then serves the first rule that applies: the hold point (AI byte +0x0F == 1),
// the team's set piece (list flag 1, the player in the team's slot +0x308, clock phase 1 before tick 30), the match
// state's own handlers (state 0 and 2), or the idle target when nothing else holds. Returns true when none of them
// applied and the team's default step must run as a tail call.
bool update_request(uint32_t request, uint32_t player, uint32_t ai, TeamRecord team, ContextPointer context) {
    constexpr uint32_t kAiHoldMode = 0x0F;          // s8: 1 = hold the point given by kHoldX / kHoldZ
    constexpr uint32_t kAiIdle = 0x1E0;             // word: nonzero blocks the idle target
    constexpr uint32_t kClockPhase = 0x12;          // s16 in the clock record
    constexpr uint32_t kClockTick = 0x28;           // word in the clock record
    constexpr uint32_t kClockRunning = 0x24;        // word in the clock record: zero allows the idle target
    constexpr int16_t kPhaseSetPiece = 1;
    constexpr int32_t kSetPieceTicks = 30;
    constexpr int32_t kStateA = 0, kStateB = 2;
    constexpr int8_t kModeHold = 1;
    constexpr uint32_t kModeHoldTarget = 1, kModeTarget = 3;
    constexpr uint32_t kHoldValue = 0x7FFF;
    constexpr uint32_t kSavedBytes = 24;            // five saved registers and the return address
    constexpr uint32_t kPushedFloat = 4;            // the first result, pushed across the second call

    const PlayerRecord self(player);
    const MatchContext ctx(context);
    store<int8_t>(request + 1, load<int8_t>(request));
    store<int8_t>(request, 0);

    const GuestFrame frame(kSavedBytes);
    if (load<uint32_t>(ai + kAiBusy) == 0 && call_game<uint32_t>(kCanMove, ai) != 0) {
        call_game<void>(kDispatchAction, side_controller(context, self.side()));
    }

    if (load<int8_t>(ai + kAiHoldMode) == kModeHold) {
        const float z = call_game<float>(kHoldZ, player);
        float x;
        {
            const GuestFrame pushed(kPushedFloat);
            store<float>(pushed[0], z);
            x = call_game<float>(kHoldX, player);
        }
        call_game<void>(kSetTargetPos, ai, kModeHoldTarget, kHoldValue, x, z);
        store<uint8_t>(ai + kAiRequest, kRequestHandled);
        return false;
    }
    if (team.list_flag() == 1 && team.slot_0x308() == static_cast<uint32_t>(self.team_slot()) &&
        load<int16_t>(load<uint32_t>(context.address + layout::kCtxClockRecord) + kClockPhase) == kPhaseSetPiece &&
        static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + layout::kCtxClockRecord) + kClockTick)) <
            kSetPieceTicks) {
        call_game<void>(kSetTargetPos, ai, kModeTarget, load<uint32_t>(ai + kAiValue), self.x(), self.z());
        store<uint8_t>(ai + kAiRequest, kRequestHandled);
        return false;
    }

    if (static_cast<int32_t>(load<uint32_t>(ctx.state())) == kStateA &&
        call_game<uint32_t>(kRequestStateA, request, player) != 0) {
        return false;
    }
    if (static_cast<int32_t>(load<uint32_t>(ctx.state())) == kStateB &&
        call_game<uint32_t>(kRequestStateB, request, player) != 0) {
        return false;
    }
    if (load<uint32_t>(load<uint32_t>(context.address + layout::kCtxClockRecord) + kClockRunning) == 0 &&
        load<uint32_t>(ai + kAiIdle) == 0) {
        call_game<void>(kSetTargetPos, ai, kModeTarget, self.word_0x2c(), self.x(), self.z());
        store<uint8_t>(ai + kAiRequest, kRequestHandled);
        return false;
    }
    if (load<uint32_t>(ai + kAiBusy) == 0 && call_game<uint32_t>(kCanMove, ai) != 0) return false;
    return true;
}

// --- 0C0BC5C6 -------------------------------------------------------------------------------------------------

constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kTrackPoint = 0x0C0BC828;       // sub_0c0bc828(player, &x, &z) -> s8, nonzero with a point
constexpr uint32_t kRequest8StepA = 0x0C0DE87A;    // request 8 when the team's list flag is 0
constexpr uint32_t kRequest8StepB = 0x0C0DAEE4;    // request 8 otherwise

}  // namespace

// Per-frame action-request update of a player's AI record (0C0BC446); `request` is the AI record's byte pair at
// +0x3C4. See update_request for the rules; when none applies, the team's default step runs as a tail call.
void ai_update_request(uint32_t request, uint32_t player, ContextPointer context) {
    const PlayerRecord self(player);
    const uint32_t ai = self.ai();
    const TeamRecord team(MatchContext(context).team(self.side()));  // read once, before the calls
    if (!update_request(request, player, ai, team, context)) return;
    if (team.list_flag() == 0) {
        tail_call_game<void>(kDefaultStepA, player);
    } else {
        tail_call_game<void>(kDefaultStepB, player);
    }
}

// Serves this frame's request (0C0BC5C6). First, a player whose flag bit 0x80 (+0x53) is set may track a point of its
// own (sub_0c0bc828) while the match state is 0 and not in phase 10; the request is then handled. Requests 1..5 then
// choose a target: the team's slot player in a free match stands still; a player with a forced point (AI +0xEC == 1)
// goes there; otherwise the ball record's player decides (heading difference over 0x4FFF, side and pass count) whether
// the request is handled as is or a fresh AI point is picked (player_ai_pick_target_point) and set or moved to.
// Request 8 runs the team's step routine.
void ai_serve_request(uint32_t request, uint32_t player, ContextPointer context) {
    constexpr uint32_t kBallSlot = 0x7E;           // s8 in the ball record: player number, -2 for none
    constexpr uint32_t kBallPasses = 0xA0;         // word in the ball record
    constexpr uint32_t kBallSlotBase = 0x58;       // address of this field (ball record +0x58) is kept in a local
    constexpr int32_t kNoPlayer = -2;
    constexpr uint8_t kTrackFlag = 0x80;
    constexpr uint32_t kStateCode = 0x00, kStatePhase = 0x04, kStateHold = 0x98;  // words in the match state
    constexpr uint32_t kStateFreeA = 0xD4;          // word in the match state: zero = free match
    constexpr uint32_t kStateSlot = 0xC0;           // word in the match state: a team slot
    constexpr uint32_t kStateTarget = 0x3C;         // word in the match state: -2 for none
    constexpr int32_t kPhaseExcluded = 10;
    constexpr uint32_t kAiForced = 0xEC;            // u8: 1 = go to the forced point
    constexpr uint32_t kAiForcedX = 0x37C, kAiForcedZ = 0x380;
    constexpr uint32_t kAiHeading = 0x84;           // s16 (low half of kAiValue)
    constexpr uint32_t kAiPointX = 0x240, kAiPointZ = 0x244;  // the point picked by player_ai_pick_target_point
    constexpr uint32_t kAiPointKind = 0x24C;        // s8: kind of the picked point
    constexpr uint32_t kAiKind = 0xA8;              // byte: copy of the kind
    constexpr uint32_t kAiPointRef = 0xAC;          // word: address of the point (the local pair below)
    constexpr int32_t kKindSetTarget = 6;           // kinds from 6 up set the target directly
    constexpr int32_t kKindRequest2 = 8;
    constexpr uint32_t kHeadingLimit = 0x4FFF;
    constexpr int32_t kPassesSameSide = 2, kPassesOtherSide = 4;
    constexpr uint32_t kModeSet = 0, kModeMove = 4;
    constexpr uint32_t kTrackFlagArg = 0, kMoveFlagArg = 1;
    constexpr uint32_t kSavedBytes = 28;            // six saved registers and the return address
    constexpr uint32_t kLocalBytes = 16;            // x, z, the slot player's side, the ball field address
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalSide = 8, kLocalBallField = 12;

    const PlayerRecord self(player);
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t ballRecord = load<uint32_t>(context.address + layout::kCtxBallRecord);
    const uint32_t ai = self.ai();
    const TeamRecord team(ctx.team(self.side()));
    store<uint32_t>(frame[kLocalBallField], ballRecord + kBallSlotBase);
    const int8_t ballSlot = load<int8_t>(ballRecord + kBallSlot);
    const int32_t passes = ballSlot == kNoPlayer ? 0 : static_cast<int32_t>(load<uint32_t>(ballRecord + kBallPasses));
    const int32_t ballSide = ballSlot == kNoPlayer ? kNoPlayer : load<int8_t>(ctx.player(ballSlot) + 0x0E);
    store<int32_t>(frame[kLocalSide], ballSide);

    if ((self.flags_0x53() & kTrackFlag) != 0) {
        const uint32_t state = ctx.state();
        if (load<uint32_t>(state + kStateCode) == 0 &&
            static_cast<int32_t>(load<uint32_t>(state + kStatePhase)) != kPhaseExcluded &&
            team.slot_0x308() != static_cast<uint32_t>(self.team_slot()) && load<uint32_t>(state + kStateHold) == 0 &&
            static_cast<int8_t>(call_game<uint32_t>(kTrackPoint, player, frame[kLocalX], frame[kLocalZ])) != 0) {
            call_game<void>(kMoveTo, ai, kModeMove, load<uint32_t>(ai + kAiValue), kTrackFlagArg,
                            load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
            store<uint8_t>(request, kRequestHandled);
        }
    }

    const uint8_t code = load<uint8_t>(request);
    if (code == 8) {
        if (team.list_flag() == 0) {
            call_game<void>(kRequest8StepA, player);
        } else {
            call_game<void>(kRequest8StepB, player);
        }
        return;
    }
    if (code < 1 || code > 5) return;

    const uint32_t state = ctx.state();
    if (load<uint32_t>(state + kStateFreeA) == 0 &&
        load<uint32_t>(state + kStateSlot) == static_cast<uint32_t>(self.team_slot())) {
        store<uint8_t>(request, kRequestHandled);
        return;
    }
    if (load<uint8_t>(ai + kAiForced) == 1) {
        store<float>(frame[kLocalX], load<float>(ai + kAiForcedX));
        store<float>(frame[kLocalZ], load<float>(ai + kAiForcedZ));
        call_game<void>(kSetTargetPos, ai, kModeSet, load<uint32_t>(ai + kAiValue), load<float>(frame[kLocalX]),
                        load<float>(frame[kLocalZ]));
        return;
    }

    // The ball record's player, when there is one and it has made passes, may make the request moot: the heading
    // difference to the player's own word +0x2C must exceed 0x4FFF, and then a teammate of the ball player needs more
    // than 2 passes, an opponent more than 4, for a fresh point to be picked.
    bool pickPoint = true;
    if (load<int8_t>(load<uint32_t>(context.address + layout::kCtxBallRecord) + kBallSlot) != kNoPlayer &&
        passes != 0) {
        const uint32_t ownHeading = self.word_0x2c();
        uint32_t difference = static_cast<uint32_t>(
            static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) - ownHeading));
        if (static_cast<int32_t>(difference) >= 0) {
            difference = static_cast<uint32_t>(
                static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) - self.word_0x2c()));
        } else {
            difference = 0u - static_cast<uint32_t>(static_cast<int16_t>(
                                  static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) - ownHeading));
        }
        if (static_cast<int32_t>(difference & 0xFFFF) > static_cast<int32_t>(kHeadingLimit)) {
            const bool sameSide = load<int32_t>(frame[kLocalSide]) == self.side();
            if (sameSide && !(passes > kPassesSameSide)) {
                pickPoint = false;
            } else if (!(load<int32_t>(frame[kLocalSide]) == self.side()) && !(passes > kPassesOtherSide)) {
                pickPoint = false;
            }
        }
    }
    if (!pickPoint) {
        store<uint8_t>(request, kRequestHandled);
        return;
    }

    call_game<void>(kPickTargetPoint, player);
    store<float>(frame[kLocalX], load<float>(ai + kAiPointX));
    store<float>(frame[kLocalZ], load<float>(ai + kAiPointZ));
    const int8_t kind = load<int8_t>(ai + kAiPointKind);
    store<int8_t>(ai + kAiKind, kind);
    const int32_t kindValue = static_cast<uint8_t>(kind);
    store<uint32_t>(ai + kAiPointRef, frame[kLocalX]);
    if (kindValue >= kKindSetTarget && static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateTarget)) != kNoPlayer) {
        call_game<void>(kSetTargetPos, ai, kModeSet, self.word_0x2c() & 0xFFFF, load<float>(frame[kLocalX]),
                        load<float>(frame[kLocalZ]));
        return;
    }
    if (load<uint8_t>(request) == 1) {
        call_game<void>(kSetTargetPos, ai, kModeSet, load<uint32_t>(ai + kAiValue), load<float>(frame[kLocalX]),
                        load<float>(frame[kLocalZ]));
        return;
    }
    // Kind 8 moves in mode 4 unless the request is 2; every other kind moves in mode 0.
    const uint32_t mode = kindValue == kKindRequest2 && load<uint8_t>(request) != 2 ? kModeMove : kModeSet;
    call_game<void>(kMoveTo, ai, mode, load<uint32_t>(ai + kAiValue), kMoveFlagArg, load<float>(frame[kLocalX]),
                    load<float>(frame[kLocalZ]));
}

// Request 8, second variant (0C0DAEE4): sets or moves the AI record towards a point. While the match flag (context
// record +0x18, byte +10) is up the record's point +0x1D0/+0x1D4 is set directly in mode 1. A record flagged at +0xB9,
// or a match state 1 in phase 6, moves to the point +0x1C8/+0x1CC; otherwise player_step_motion proposes the point,
// and the team's slot +0x334 player moves there in mode 4, everyone else in mode 1. The "value" of each move is
// player_ease_heading_to_point(player, 0); the move routine 0C0C873C takes a fifth, stacked argument, always 0. Returns the result of
// the last call, which the original leaves in place.
int32_t ai_request8_move_to_point(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPointValue =
        0x0C0E3584;   // player_ease_heading_to_point(player, 0) -> the "value" word of a move
    constexpr uint32_t kStepMotion = 0x0C0C97B6;   // player_step_motion(ai, &x, &z)
    constexpr uint32_t kMoveToStacked =
        0x0C0C873C;  // player_move_to_refined(ai, mode, value, flag, x, z; stacked word)
    constexpr uint32_t kCtxFlagRecord = 0x18;      // match context word: record whose byte +10 is a flag
    constexpr uint32_t kFlagByte = 10;
    constexpr uint32_t kAiDirectX = 0x1D0, kAiDirectZ = 0x1D4;
    constexpr uint32_t kAiMoveX = 0x1C8, kAiMoveZ = 0x1CC;
    constexpr uint32_t kAiForceMove = 0xB9;        // s8: 1 = move to kAiMoveX / kAiMoveZ
    constexpr uint32_t kStateCode = 0x98, kStatePhase = 0x9C;  // word and u8 in the match state
    constexpr uint8_t kPhaseMove = 6;
    constexpr uint32_t kTeamSlot = 0x334;          // word in the team record: a team slot
    constexpr uint32_t kModeSet = 1, kModeMove = 1, kModeSlot = 4;
    constexpr uint32_t kSavedBytes = 16;           // three registers and the return address
    constexpr uint32_t kLocalBytes = 12;           // the point and the team record
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalTeam = 8;
    constexpr uint32_t kStackedArguments = 8;      // two zero words pushed; the second is the move's fifth argument

    const PlayerRecord self(player);
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    store<uint32_t>(frame[kLocalTeam], ctx.team(self.side()));
    const uint32_t ai = self.ai();

    if (load<int8_t>(load<uint32_t>(context.address + kCtxFlagRecord) + kFlagByte) != 0) {
        store<float>(frame[kLocalZ], load<float>(ai + kAiDirectZ));
        store<float>(frame[kLocalX], load<float>(ai + kAiDirectX));
        const uint32_t value = call_game<uint32_t>(kPointValue, player, 0u);
        return call_game<int32_t>(kSetTargetPos, ai, kModeSet, value, load<float>(frame[kLocalX]),
                                  load<float>(frame[kLocalZ]));
    }

    uint32_t mode = kModeMove;
    if (load<int8_t>(ai + kAiForceMove) == 1 ||
        (load<uint32_t>(ctx.state() + kStateCode) == 1 && load<uint8_t>(ctx.state() + kStatePhase) == kPhaseMove)) {
        store<float>(frame[kLocalZ], load<float>(ai + kAiMoveZ));
        store<float>(frame[kLocalX], load<float>(ai + kAiMoveX));
    } else {
        call_game<void>(kStepMotion, ai, frame[kLocalX], frame[kLocalZ]);
        if (static_cast<uint32_t>(self.team_slot()) == load<uint32_t>(load<uint32_t>(frame[kLocalTeam]) + kTeamSlot)) {
            mode = kModeSlot;
        }
    }

    uint32_t value;
    {
        const GuestFrame pushed(kStackedArguments);
        store<uint32_t>(pushed[0], 0);
        store<uint32_t>(pushed[4], 0);
        value = call_game<uint32_t>(kPointValue, player, 0u);
    }
    const GuestFrame stacked(kStackedArguments / 2);
    store<uint32_t>(stacked[0], 0);
    return call_game<int32_t>(kMoveToStacked, ai, mode, value, 0u, load<float>(frame[kLocalX]),
                              load<float>(frame[kLocalZ]));
}

// The per-frame AI tick of one AI record (0C0E66DC): latches the previous state, refreshes the gate byte +0x16, runs
// the routines of the record's mode (+0x17: 1 role refresh, 2 team step and pass checks, 3 pass wait, anything else
// clears the action words), then the state resync, the move reset, both request updates on +0x3C4, the move delta and
// the action-state update (on this record while +8 is set, else through the side controller), picks the reference
// word +0x60 from the request and the record's flags, updates the role pose and ends with a tail call to 0C0E77AC.
void player_ai_tick(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kLatchPrevState = 0x0C0E8414;
    constexpr uint32_t kModeGateCheck = 0x0C0E825A;
    constexpr uint32_t kRefreshRoleFlags = 0x0C0E68FE;
    constexpr uint32_t kUpdateRoleMaskB = 0x0C0E6EB4;
    constexpr uint32_t kUpdateRoleMaskC = 0x0C0E70FE;
    constexpr uint32_t kCancelInvalidPass = 0x0C0E718C;
    constexpr uint32_t kUpdatePassTarget = 0x0C0E7248;
    constexpr uint32_t kTeamStepA = 0x0C07C608;        // list flag 0
    constexpr uint32_t kTeamStepB = 0x0C07BE24;        // ai_snap_heading_step, list flag 1
    constexpr uint32_t kSyncStateFlag = 0x0C068F28;
    constexpr uint32_t kPassWait = 0x0C0E7532;
    constexpr uint32_t kResyncState = 0x0C0E6AA0;
    constexpr uint32_t kResetMoveState = 0x0C0E6A66;
    constexpr uint32_t kUpdateMoveDelta = 0x0C0E6494;
    constexpr uint32_t kUpdateActionState = 0x0C0E77E4;
    constexpr uint32_t kCheckThreshold = 0x0C09CB84;
    constexpr uint32_t kCheckAirborne = 0x0C09CEC8;
    constexpr uint32_t kUpdateRolePose = 0x0C0E68E0;
    constexpr uint32_t kTickTail = 0x0C0E77AC;

    constexpr uint32_t kAiSide = 0x0C;            // s8: side, index into MatchContext::team
    constexpr uint32_t kAiGateDone = 0x15;        // s8: nonzero = the gate is open without checking
    constexpr uint32_t kAiGate = 0x16;            // byte: result of the gate check
    constexpr uint32_t kAiMode = 0x17;            // u8: 1, 2, 3 or other
    constexpr uint32_t kAiStateA = 0x18, kAiStateB = 0x19;  // s8 pair compared in mode 2
    constexpr uint32_t kAiSyncRecord = 0x274;     // sub-record synchronised in mode 2
    constexpr uint32_t kAiReference = 0x60;       // word: reference picked below
    constexpr uint32_t kAiReferenceA = 0x34, kAiReferenceB = 0x238, kAiReferenceC = 0x21C;
    constexpr uint32_t kAiFlagB = 0x23C;          // s8: 1 selects kAiReferenceB
    constexpr uint32_t kControllerAi = 4;         // controller record word: its AI record
    constexpr uint32_t kSavedBytes = 16;          // two saved registers, the return address and one local
    constexpr uint32_t kLocalTeam = 0;

    const MatchContext ctx(context);
    {
        const GuestFrame frame(kSavedBytes);
        const uint32_t team = ctx.team(load<int8_t>(ai + kAiSide));
        const uint32_t player = load<uint32_t>(ai);
        store<uint32_t>(frame[kLocalTeam], team);
        call_game<void>(kLatchPrevState, ai);
        if (load<int8_t>(ai + kAiGateDone) == 0) {
            store<uint8_t>(ai + kAiGate, static_cast<uint8_t>(call_game<uint32_t>(kModeGateCheck, ai)));
        } else {
            store<uint8_t>(ai + kAiGate, 1);
        }

        switch (load<uint8_t>(ai + kAiMode)) {
            case 1:
                call_game<void>(kRefreshRoleFlags, ai);
                call_game<void>(kUpdateRoleMaskB, ai);
                call_game<void>(kUpdateRoleMaskC, ai);
                call_game<void>(kCancelInvalidPass, ai);
                call_game<void>(kUpdatePassTarget, ai);
                break;
            case 2:
                if (TeamRecord(load<uint32_t>(frame[kLocalTeam])).list_flag() == 0) {
                    call_game<void>(kTeamStepA, ai);
                } else {
                    call_game<void>(kTeamStepB, ai);
                }
                call_game<void>(kCancelInvalidPass, ai);
                call_game<void>(kUpdatePassTarget, ai);
                if (load<int8_t>(ai + kAiStateA) != load<int8_t>(ai + kAiStateB)) {
                    call_game<void>(kSyncStateFlag, ai + kAiSyncRecord, player);
                }
                break;
            case 3: call_game<void>(kPassWait, ai); break;
            default:
                // No mode: clear the action words (-1 marks the two target indices as unset).
                store<uint32_t>(ai + 0x24, 0);
                store<int32_t>(ai + 0x1C, -1);
                store<int32_t>(ai + 0x20, -1);
                store<uint32_t>(ai + 0x28, 0);
                store<uint32_t>(ai + 0x2C, 0);
                store<uint32_t>(ai + 0x30, 0);
                store<uint8_t>(ai + kAiStateA, 0);
                store<uint8_t>(ai + 0x68, 0);
                store<uint8_t>(ai + 0x339, 0);
                break;
        }

        call_game<void>(kResyncState, ai);
        call_game<void>(kResetMoveState, ai);
        call_game<void>(0x0C0BC446, ai + kAiRequest, player);
        call_game<void>(0x0C0BC5C6, ai + kAiRequest, player);
        call_game<void>(kUpdateMoveDelta, ai);
        if (load<uint32_t>(ai + kAiBusy) != 0) {
            call_game<void>(kUpdateActionState, ai);
        } else {
            const uint32_t controller = side_controller(context, load<int8_t>(ai + kAiSide));
            if (call_game<uint32_t>(kCheckThreshold, controller) != 0) {
                call_game<void>(kCheckAirborne, controller);
            } else {
                call_game<void>(kUpdateActionState, load<uint32_t>(controller + kControllerAi));
            }
        }

        uint32_t reference;
        if (load<uint8_t>(ai + kAiRequest) == 1) {
            reference = load<uint32_t>(ai + kAiReferenceA);
        } else if (load<int8_t>(ai + kAiFlagB) == 1) {
            reference = load<uint32_t>(ai + kAiReferenceB);
        } else {
            reference = load<uint32_t>(ai + kAiReferenceC);
        }
        store<uint32_t>(ai + kAiReference, reference);
        call_game<void>(kUpdateRolePose, ai, 0u);
    }
    tail_call_game<void>(kTickTail, ai);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC446, ai_update_request, game::player::ai_update_request)
VS2_GAME_FUNCTION(0x0C0BC5C6, ai_serve_request, game::player::ai_serve_request)
VS2_GAME_FUNCTION(0x0C0DAEE4, ai_request8_move_to_point, game::player::ai_request8_move_to_point)
VS2_GAME_FUNCTION(0x0C0E66DC, player_ai_tick, game::player::player_ai_tick)
