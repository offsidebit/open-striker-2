// Pass bookkeeping of a player's AI: cancelling a pass request that no longer holds, the per-frame pass wait, and
// running the action an event-list entry asks for.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kCheckThreshold =
    0x0C09CB84;   // player_target_action_code_ge_71(input) -> non-zero when over the threshold
constexpr uint32_t kCancelInvalidPass = 0x0C0E718C;  // player_ai_cancel_invalid_pass(ai)
constexpr uint32_t kUpdatePassTarget = 0x0C0E7248;   // ai_update_pass_state(ai)
constexpr uint32_t kSyncStateFlag = 0x0C068F28;      // player_sync_state_flag(block, value)
constexpr uint32_t kRunEventAction = 0x0C0DBDC4;     // player_run_event_action(player, number) -> code
constexpr uint32_t kTimerGate = 0x0C0E3828;          // player_ai_mark_player_on_cycle(player, number, limit, window)
constexpr uint32_t kSetTargetIfFree = 0x0C0E4C18;    // player_set_target_if_free(ai, candidate)
constexpr uint32_t kTrySwitchState = 0x0C0E4A44;     // player_try_switch_state(ai, index) -> 1 when switched
constexpr uint32_t kSteeringTarget = 0x0C0CA3CE;     // player_receiver_lead_point(team byte, number, x*, z*)
constexpr uint32_t kPickSideParam = 0x0C0E3584;      // player_ease_heading_to_point(player, mode) -> value
constexpr uint32_t kMoveTo = 0x0C0C86E4;             // player_move_to(ai, mode, value, flag, x, z)
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;    // player_check_match_owner() -> 1 when it holds
constexpr uint32_t kField78Active = 0x0C0E52C2;      // player_get_field78_active(ai) -> byte
constexpr uint32_t kField78Inactive = 0x0C0E52A4;    // player_get_field78_inactive(ai) -> byte

constexpr uint32_t kAiTeamByte = 0x0C;     // s8 in the AI record and the player
constexpr uint32_t kAiState = 0x18, kAiPreviousState = 0x19;  // s8
constexpr uint32_t kAiStateBlock = 0x274;  // inline record handed to the state routines

constexpr uint32_t kNoneWord = 0xFFFFFFFF;  // -1

}  // namespace

// Cancels the AI's pass request (+0x1C and +0x20 to -1, +0x24 and +0x30 to 0) when it no longer holds:
//  * its count +0x24 is not positive;
//  * +0x08 is set, the world state is 2 and the player's object is neither of kind 29 (+0x11) nor 15 (+0x10);
//  * the object's type (+0x13) is 1, 2 or 4, unless the object's +0x18 is 1 and the AI's +0x2E5 is set;
//  * for a team whose list flag is 1 and a request of kind 4: the object's +0x11 is 15 or 16 while the world's
//    +0x3958 is clear, or the state's +0xE8 is below 4 while the team's +0x310 is too.
void player_ai_cancel_invalid_pass(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kRequestFirst = 0x1C, kRequestSecond = 0x20;  // words, -1 = none
    constexpr uint32_t kRequestCount = 0x24, kRequestWord = 0x30;    // words cleared with the request
    constexpr uint32_t kAiFlag08 = 0x08;
    constexpr uint32_t kAiExempt = 0x2E5;     // s8
    constexpr uint32_t kObjectKind = 0x10, kObjectSubKind = 0x11, kObjectType = 0x13, kObjectHold = 0x18;
    constexpr uint32_t kPlayerSlot = 0x44;    // s16: index into the context's object array
    constexpr uint32_t kWorldState = 0x00, kWorldGate = 0x3958;  // s8
    constexpr uint32_t kStateCounter = 0xE8;  // word in the match state record
    constexpr uint32_t kTeamCounter = 0x310;  // word in the team record
    constexpr uint32_t kRequestKind = 4;
    constexpr uint32_t kCounterMin = 4;
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(ai);
    const int32_t slot = load<int16_t>(player + kPlayerSlot);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(slot));
    const uint32_t team = ctx.team(load<int8_t>(ai + kAiTeamByte));
    const uint8_t type = static_cast<uint8_t>(load<int8_t>(object + kObjectType));
    const auto cancel = [&]() {
        store<uint32_t>(ai + kRequestSecond, kNoneWord);
        store<uint32_t>(ai + kRequestFirst, kNoneWord);
        store<uint32_t>(ai + kRequestWord, 0);
        store<uint32_t>(ai + kRequestCount, 0);
    };

    if (static_cast<int32_t>(load<uint32_t>(ai + kRequestCount)) <= 0) return cancel();
    if (load<uint32_t>(ai + kAiFlag08) != 0 && load<int8_t>(ctx.world() + kWorldState) == 2 &&
        load<uint8_t>(object + kObjectSubKind) != 29 && load<uint8_t>(object + kObjectKind) != 15) {
        return cancel();
    }
    const bool exempt = load<uint8_t>(object + kObjectHold) == 1 && load<int8_t>(ai + kAiExempt) != 0;
    if (!exempt && (type == 1 || type == 2 || type == 4)) return cancel();

    if (load<int8_t>(team + kTeamListFlag) != 1) return;
    if (load<uint32_t>(ai + kRequestFirst) != kRequestKind) return;
    const uint8_t subKind = load<uint8_t>(object + kObjectSubKind);
    if ((subKind == 15 || subKind == 16) && load<int8_t>(ctx.world() + kWorldGate) == 0) return cancel();
    if (load<uint32_t>(ctx.state() + kStateCounter) < kCounterMin) return cancel();
    if (load<uint32_t>(team + kTeamCounter) >= kCounterMin) return;
    cancel();
}

// The per-frame pass wait of an AI. When the team's input record (context +0x54) is over its threshold, or it is
// active (+0x0E or +0x16) while the AI's +0x2FE is 1, the AI's state and +0x339 become 8. Otherwise the pass request
// is checked and its target updated, and a state change (+0x18 against +0x19) is passed on to the state block with
// the input record's first word.
void player_ai_update_pass_wait(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kContextInputs = 0x54;  // pointers indexed by the AI's team byte
    constexpr uint32_t kInputActiveA = 0x0E, kInputActiveB = 0x16;  // s8
    constexpr uint32_t kAiPosture = 0x2FE;     // u8
    constexpr uint32_t kAiStateCopy = 0x339;
    constexpr uint8_t kStateWaiting = 8;
    constexpr uint32_t kFrameBytes = 16;       // r12, r13, pr and 4 bytes of locals
    const uint32_t input =
        load<uint32_t>(context.address + kContextInputs +
                       4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiTeamByte))));
    const auto set_waiting = [&]() {
        store<uint8_t>(ai + kAiState, kStateWaiting);
        store<uint8_t>(ai + kAiStateCopy, kStateWaiting);
    };
    uint32_t inputWord;
    {
        const GuestFrame frame(kFrameBytes);
        store<uint32_t>(frame[0], load<uint32_t>(input));
        if (call_game<int32_t>(kCheckThreshold, input) != 0) return set_waiting();
        if ((load<int8_t>(input + kInputActiveA) != 0 || load<int8_t>(input + kInputActiveB) != 0) &&
            load<uint8_t>(ai + kAiPosture) == 1) {
            return set_waiting();
        }
        call_game<void>(kCancelInvalidPass, ai);
        call_game<void>(kUpdatePassTarget, ai);
        if (load<int8_t>(ai + kAiState) == load<int8_t>(ai + kAiPreviousState)) return;
        inputWord = load<uint32_t>(frame[0]);
    }
    tail_call_game<void>(kSyncStateFlag, ai + kAiStateBlock, inputWord);  // a tail jump in the original
}

// Runs the action of the event-list B entry `entry` (its word +8 is a player number) for `player`.
int32_t player_run_event_slot(uint32_t player, uint32_t entry) {
    constexpr uint32_t kEntryWord = 0x08;
    const uint32_t number =
        load<uint32_t>(kEventListB + kEventListEntries + kEventEntrySize * (entry & 0xFF) + kEntryWord);
    return call_game<int32_t>(kRunEventAction, player, number);  // a tail jump in the original
}

// The action for the player number `number`: runs the timer gate (limit 90, window 30), offers the player's team
// byte as target to that player's AI, then either takes state switch 7 (returning the AI's +0x3C4) or moves the AI
// to the steering target of `number` with the side parameter of mode 2 (returning 7).
int32_t player_run_event_action(uint32_t player, uint32_t number, ContextPointer context) {
    constexpr int32_t kGateLimit = 90, kGateWindow = 30;
    constexpr int32_t kSwitchIndex = 7;
    constexpr uint32_t kAiSwitchResult = 0x3C4;  // s8
    constexpr uint32_t kSideMode = 2;
    constexpr uint32_t kMoveMode = 3, kMoveFlag = 1;
    constexpr int32_t kMoved = 7;
    constexpr uint32_t kFrameBytes = 24;         // r11-r13, pr and 8 bytes of locals
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    call_game<void>(kTimerGate, player, number, kGateLimit, kGateWindow);
    const uint32_t otherAi = load<uint32_t>(ctx.player(static_cast<int32_t>(number)) + Player::kTeamPointer);
    call_game<void>(kSetTargetIfFree, otherAi, static_cast<int32_t>(load<int8_t>(player + kAiTeamByte)));
    if (call_game<int32_t>(kTrySwitchState, ai, kSwitchIndex) == 1) return load<int8_t>(ai + kAiSwitchResult);
    const uint32_t x = frame[0], z = frame[4];
    call_game<void>(kSteeringTarget, static_cast<int32_t>(load<int8_t>(player + kAiTeamByte)), number, x, z);
    const uint32_t value = call_game<uint32_t>(kPickSideParam, player, kSideMode);
    call_game<void>(kMoveTo, ai, kMoveMode, value, kMoveFlag, load<float>(x), load<float>(z));
    return kMoved;
}

// The list-A counterpart of player_run_event_action without the target offer and state switch: for the player
// number in the word +8 of list-A entry `entry`, runs the timer gate and moves the AI (mode 4) to the steering target
// of that number with the side parameter of mode 2. Returns 7.
int32_t player_act_timed_submit_list_a_steering(uint32_t player, uint32_t entry) {
    constexpr uint32_t kEntryWord = 0x08;
    constexpr int32_t kGateLimit = 90, kGateWindow = 30;
    constexpr uint32_t kSideMode = 2;
    constexpr uint32_t kMoveMode = 4, kMoveFlag = 1;
    constexpr int32_t kMoved = 7;
    constexpr uint32_t kFrameBytes = 24;  // r12, r13, pr and 12 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t x = frame[0], z = frame[4];
    store<uint32_t>(frame[8], load<uint32_t>(player + Player::kTeamPointer));
    const uint32_t number =
        load<uint32_t>(kEventListA + kEventListEntries + kEventEntrySize * (entry & 0xFF) + kEntryWord);
    call_game<void>(kTimerGate, player, number, kGateLimit, kGateWindow);
    call_game<void>(kSteeringTarget, static_cast<int32_t>(load<int8_t>(player + kAiTeamByte)), number, x, z);
    const uint32_t value = call_game<uint32_t>(kPickSideParam, player, kSideMode);
    call_game<void>(kMoveTo, load<uint32_t>(frame[8]), kMoveMode, value, kMoveFlag, load<float>(x), load<float>(z));
    return kMoved;
}

// Whether the player may act now: its AI is not held (+0xEC != 1), the match allows it (context record +0x140 is 1
// or player_check_match_owner holds), its posture (+0x2FE) is 14, its distance (+0x220) is at most 2.5 and its
// block gate (+0xD0) is 3 or 4; and then the active +0x78 byte is set, or the inactive one is neither 0 nor 8.
int32_t player_can_act(uint32_t player, ContextPointer context) {
    constexpr uint32_t kAiGate = 0xD0;       // u8: 3 and 4 qualify
    constexpr uint32_t kAiHeld = 0xEC;       // u8
    constexpr uint32_t kAiPosture = 0x2FE;   // u8
    constexpr uint8_t kPostureReady = 14;
    constexpr uint32_t kAiDistance = 0x220;  // float
    constexpr float kReach = 2.5f;
    constexpr uint32_t kContextMatch = 0x14, kMatchFree = 0x140;  // pointer in the context, word in it
    constexpr uint8_t kInactiveBlocked = 8;
    constexpr uint32_t kFrameBytes = 20;     // r11-r13, pr and 4 bytes of locals
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    const uint8_t gate = static_cast<uint8_t>(load<int8_t>(ai + kAiGate));
    if (load<uint8_t>(ai + kAiHeld) == 1) return 0;
    const GuestFrame frame(kFrameBytes);
    if (load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchFree) != 1 &&
        call_game<int32_t>(kCheckMatchOwner, player) != 1) {
        return 0;
    }
    if (load<uint8_t>(ai + kAiPosture) != kPostureReady) return 0;
    if (load<float>(ai + kAiDistance) > kReach) return 0;
    if (gate != 4 && gate != 3) return 0;
    store<uint8_t>(frame[0], static_cast<uint8_t>(call_game<int32_t>(kField78Active, ai)));
    const uint8_t inactive = static_cast<uint8_t>(call_game<int32_t>(kField78Inactive, ai));
    if (load<int8_t>(frame[0]) != 0) return 1;
    if (inactive == 0 || inactive == kInactiveBlocked) return 0;
    return 1;
}

// Moves the AI (mode 4) to the point stored in list-B entry `entry` (its floats +0x0C/+0x10) with the side parameter
// of mode 0. Returns 7.
int32_t player_move_slot(uint32_t player, uint32_t entry) {
    constexpr uint32_t kEntryX = 0x0C, kEntryZ = 0x10;
    constexpr uint32_t kSideMode = 0;
    constexpr uint32_t kMoveMode = 4, kMoveFlag = 1;
    constexpr int32_t kMoved = 7;
    constexpr uint32_t kFrameBytes = 20;  // fr14, fr15, pr and 8 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t slot = kEventListB + kEventListEntries + kEventEntrySize * (entry & 0xFF);
    const float x = load<float>(slot + kEntryX);
    const float z = load<float>(slot + kEntryZ);
    const uint32_t value = call_game<uint32_t>(kPickSideParam, player, kSideMode);
    call_game<void>(kMoveTo, ai, kMoveMode, value, kMoveFlag, x, z);
    return kMoved;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E718C, player_ai_cancel_invalid_pass, game::player::player_ai_cancel_invalid_pass)
VS2_GAME_FUNCTION(0x0C0E7532, player_ai_update_pass_wait, game::player::player_ai_update_pass_wait)
VS2_GAME_FUNCTION(0x0C0DB248, player_run_event_slot, game::player::player_run_event_slot)
VS2_GAME_FUNCTION(0x0C0DBDC4, player_run_event_action, game::player::player_run_event_action)
VS2_GAME_FUNCTION(0x0C0DF114, player_act_timed_submit_list_a_steering,
                  game::player::player_act_timed_submit_list_a_steering)
VS2_GAME_FUNCTION(0x0C0BD282, player_can_act, game::player::player_can_act)
VS2_GAME_FUNCTION(0x0C0DB174, player_move_slot, game::player::player_move_slot)
