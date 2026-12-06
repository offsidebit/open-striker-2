// Per-side passes that hand event codes to a team's players: the AI records' pending code (+488, refreshed from +492)
// is pushed for every player of the side, the clock phases 12 and 23 push code 20, the control state pushes codes 18
// and 17 for the marked players, and the team step runs the team updates and pushes the role codes 3, 10 and 2.
#include <cstdint>
#include <optional>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kQueuePush = 0x0C10297A;     // player_event_queue_push(player, code)
constexpr uint32_t kQueuePushEx = 0x0C102A20;   // player_event_queue_push_ex(player, code, word)
constexpr uint32_t kQueuePushRev = 0x0C102AB6;  // player_event_queue_push_rev(player, code, x, z)
constexpr uint32_t kDispatchFocus = 0x0C0B7D8E;  // team_dispatch_focus_decision(side)
constexpr uint32_t kDispatchLatch = 0x0C0B8C1A;  // team_dispatch_side_routine_latch_676c(side)
constexpr uint32_t kPushPendingActive = 0x0C0B7DDA;  // player_event_queue_push_step(side)
constexpr uint32_t kPushPendingAll = 0x0C0B7EE8;     // player_event_queue_push_alt(side)
constexpr uint32_t kTeamSteps[] = {
    0x0C101E40,  // team_update_action_targets(team)
    0x0C100848,  // team_update_codes(team)
    0x0C100B2C,  // team_update_role_codes(team)
    0x0C100DB2,  // team_choose_marked_pair(team)
    0x0C101014,  // team_update_target_slot(team)
    0x0C100780,  // team_select_candidate(team)
    0x0C10140C,  // team_assign_attacker_marks(team)
};
constexpr uint32_t kAssignPairRoles = 0x0C1030B0;      // team_assign_pair_roles(record, side)
constexpr uint32_t kAssignPairRolesLane = 0x0C10334A;  // team_assign_pair_roles_lane(record, side)
constexpr uint32_t kBuildSupportChain = 0x0C104508;    // team_build_support_chain(record, side)

constexpr uint32_t kFrameCounter = 0x0C29E19E;  // u16: frames of the match clock

// Match context words.
constexpr uint32_t kCtxState = 8;     // pointer: match state (code +4, focus player +124, s8 +136)
constexpr uint32_t kCtxRoles = 48;    // pointer: record handed to the pair-role routines (players +8, marks +20)
constexpr uint32_t kCtxClockRecord = 52;  // pointer: clock (phase s16 +16, elapsed +32)

constexpr uint32_t kClockPhase = 16, kClockElapsed = 32;
constexpr uint32_t kStateCode = 4, kStateFocus = 124, kStateFocusBias = 136;
constexpr uint32_t kWorldLaneFlag = 14680;  // s8 of the world record

// Team record.
constexpr uint32_t kTeamOther = 1;                       // s8: index of the opposing team
constexpr uint32_t kTeamFirst = 4, kTeamSecond = 8, kTeamLast = 44;  // player numbers
constexpr uint32_t kTeamMarked = 632;                    // word: player number or -2
constexpr uint32_t kTeamRolePlayers = 644;               // two words: player numbers or -2
constexpr uint32_t kTeamRoleWords = 652;                 // two words handed with code 10
constexpr uint32_t kTeamKeyPlayer = 776;                 // word: player number
constexpr uint32_t kTeamKeyWord = 796;                   // word handed with code 18

// Control record (match context +24).
constexpr uint32_t kControlState = 10;                   // u8
constexpr uint32_t kControlMarker = 13, kControlFirst = 14, kControlSecond = 15;  // s8
constexpr uint32_t kControlCodes = 236;                  // words indexed by a player's s8 +13

// Player and AI records.
constexpr uint32_t kPlayerFlags = 24;     // word: bit 9 keeps the pending code back
constexpr uint32_t kPlayerSlot = 13;      // s8
constexpr uint32_t kAiPlayer = 4;         // word: player number
constexpr uint32_t kAiTeamBias = 14;      // s8
constexpr uint32_t kAiEventCode = 120;    // u8: the code last pushed
constexpr uint32_t kAiPointX = 464, kAiPointZ = 468;
constexpr uint32_t kAiPendingEnabled = 480, kAiPendingCode = 488, kAiNextCode = 492;

constexpr int32_t kNone = -2;
constexpr uint32_t kFrameWindow = 1130;
constexpr int32_t kLateElapsed = 1440;

uint32_t ai_of(const MatchContext& ctx, int32_t player) { return load<uint32_t>(ctx.player(player) + Player::kTeamPointer); }

// The body shared by the two pending-code passes: refreshes the AI record's pending code from the next one and
// pushes it when there is one.
void push_pending_code(uint32_t ai, ContextPointer context) {
    if (load<uint32_t>(ai + kAiPendingEnabled) == 0) return;
    if (load<uint32_t>(ai + kAiNextCode) != load<uint32_t>(ai + kAiPendingCode))
        store<uint32_t>(ai + kAiPendingCode, load<uint32_t>(ai + kAiNextCode));
    if (load<uint32_t>(ai + kAiPendingCode) == 0) return;
    call_game(kQueuePush, load<uint32_t>(ai + kAiPlayer), load<uint32_t>(ai + kAiPendingCode), context);
}

}  // namespace

// player_event_queue_push_step @0C0B7DDA: for every player of side `side` whose flags word +24 has bit 9 clear,
// pushes the AI record's pending code (see push_pending_code).
void push_pending_codes_active(uint32_t side, ContextPointer context) {
    const GuestFrame frame(24);  // r9..r13 and pr
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    for (int32_t number = load<int32_t>(team + kTeamFirst); number <= load<int32_t>(team + kTeamLast); ++number) {
        loop_back_edge(0x0C0B7E24);
        const uint32_t player = ctx.player(number);
        const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
        if (((load<uint32_t>(player + kPlayerFlags) >> 9) & 1) != 0) continue;
        push_pending_code(ai, context);
    }
}

// player_event_queue_push_alt @0C0B7EE8: pushes the pending code of every player of side `side`.
void push_pending_codes_all(uint32_t side, ContextPointer context) {
    const GuestFrame frame(20);  // r10..r13 and pr
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    for (int32_t number = load<int32_t>(team + kTeamFirst); number <= load<int32_t>(team + kTeamLast); ++number) {
        loop_back_edge(0x0C0B7F18);
        push_pending_code(ai_of(ctx, number), context);
    }
}

// player_dispatch_focus_decision_thunk @0C102C64: the focus decision of side `side`, then its pending codes.
void dispatch_focus_then_push(int8_t side, ContextPointer context) {
    {
        const GuestFrame frame(8);  // pr and the side byte
        store<int8_t>(frame[0], side);
        call_game(kDispatchFocus, static_cast<int32_t>(load<int8_t>(frame[0])), context);
        side = load<int8_t>(frame[0]);
    }
    tail_call_game(kPushPendingActive, static_cast<int32_t>(side), context);
}

// player_dispatch_side_latch_676_thunk @0C102C4E: the side routine latch of side `side`, then its pending codes.
void dispatch_latch_then_push(int8_t side, ContextPointer context) {
    {
        const GuestFrame frame(8);  // pr and the side byte
        store<int8_t>(frame[0], side);
        call_game(kDispatchLatch, static_cast<int32_t>(load<int8_t>(frame[0])), context);
        side = load<int8_t>(frame[0]);
    }
    tail_call_game(kPushPendingAll, static_cast<int32_t>(side), context);
}

// player_event_push_offsets_1130 @0C102C98: the clock- and control-driven codes of side `side`.
//  * Clock phase 12, once the frame counter passes 1130: code 20 for each player whose slot (+13 mod 11) * 10 is
//    below the frames past 1130.
//  * Clock phase 23, before 1440 elapsed frames: code 20 for every player.
//  * Clock phase 19: nothing. Otherwise by the control state: 3 pushes code 18 for the key player (team +776) with the
//    opposing team's word +796; 2 does the same, then code 18 for the control's first player (with its marker) and,
//    when the second player differs, code 17 for it at its AI point; 4 does the same as 3, then code 19 for the
//    players from the second one on (not the key player) whose control code is not 0, 1 or 3.
void push_clock_codes(uint32_t side, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t clock = context_word(context, kCtxClockRecord);
    const int16_t phase = load<int16_t>(clock + kClockPhase);
    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    // r9..r13, pr and 8 bytes of locals.
    std::optional<GuestFrame> frame;
    frame.emplace(32);
    if (phase == 12) {
        if (!(static_cast<int32_t>(load<uint16_t>(kFrameCounter)) > static_cast<int32_t>(kFrameWindow))) return;
        for (int32_t number = load<int32_t>(team + kTeamFirst); number <= load<int32_t>(team + kTeamLast); ++number) {
            loop_back_edge(0x0C102CD2);
            const int32_t slot = load<int8_t>(ctx.player(number) + kPlayerSlot);
            const int32_t turn = game_mod(slot, 11);
            const int32_t past = static_cast<int32_t>(load<uint16_t>(kFrameCounter)) - static_cast<int32_t>(kFrameWindow);
            if (!(turn * 10 >= past)) call_game(kQueuePush, number, 20, context);
        }
        return;
    }
    if (phase == 23) {
        if (load<int32_t>(clock + kClockElapsed) >= kLateElapsed) return;
        for (int32_t number = load<int32_t>(team + kTeamFirst); number <= load<int32_t>(team + kTeamLast); ++number) {
            loop_back_edge(0x0C102D22);
            call_game(kQueuePush, number, 20, context);
        }
        return;
    }
    if (load<int16_t>(context_word(context, kCtxClockRecord) + kClockPhase) == 19) return;

    const uint32_t keyPlayer = load<uint32_t>(team + kTeamKeyPlayer);
    const uint32_t keyWord = load<uint32_t>(ctx.team(load<int8_t>(team + kTeamOther)) + kTeamKeyWord);
    const uint8_t state = load<uint8_t>(context_word(context, kCtxControlRecord) + kControlState);
    if (state == 3) {
        frame.reset();
        tail_call_game(kQueuePushEx, keyPlayer, 18, keyWord, context);
        return;
    }
    if (state == 2) {
        call_game(kQueuePushEx, keyPlayer, 18, keyWord, context);
        uint32_t control = context_word(context, kCtxControlRecord);
        if (load<int8_t>(control + kControlFirst) != kNone) {
            store<uint32_t>((*frame)[0], control);
            const int32_t marker = load<int8_t>(control + kControlMarker);
            call_game(kQueuePushEx, static_cast<int32_t>(load<int8_t>(load<uint32_t>((*frame)[0]) + kControlFirst)), 18,
                      marker, context);
        }
        control = context_word(context, kCtxControlRecord);
        const int8_t second = load<int8_t>(control + kControlSecond);
        if (second == kNone) return;
        if (load<int8_t>(control + kControlFirst) == second) return;
        control = context_word(context, kCtxControlRecord);
        store<uint32_t>((*frame)[4], control);
        const int8_t player = load<int8_t>(control + kControlSecond);
        store<int8_t>((*frame)[0], player);
        const uint32_t ai = ai_of(ctx, player);
        const float x = load<float>(ai + kAiPointX), z = load<float>(ai + kAiPointZ);
        const int32_t number = load<int8_t>((*frame)[0]);
        frame.reset();
        tail_call_game(kQueuePushRev, number, 17, x, z, context);
        return;
    }
    if (state == 4) {
        call_game(kQueuePushEx, keyPlayer, 18, keyWord, context);
        for (int32_t number = load<int32_t>(team + kTeamSecond); number <= load<int32_t>(team + kTeamLast); ++number) {
            loop_back_edge(0x0C102E02);
            const int32_t slot = load<int8_t>(ctx.player(number) + kPlayerSlot);
            const int32_t code = load<int32_t>(context_word(context, kCtxControlRecord) + kControlCodes +
                                               4 * static_cast<uint32_t>(slot));
            if (static_cast<uint32_t>(number) == keyPlayer) continue;
            if (code == 0 || code == 1 || code == 3) continue;
            call_game(kQueuePush, number, 19, context);
        }
    }
}

// player_event_queue_push_codes @0C102E50: the team step of side `side`.
//  * Clock phase 6: pushes code 12 (13 while the focus player's AI bias +14 plus the state's +136 is below 2) for the
//    match state's focus player.
//  * Otherwise runs the seven team updates, then by the match state code the pair-role assignment (codes 0-3: plain;
//    6, 7: by lane; 4, 5, 8, 9: by lane when the world flag +14680 is set; 10: nothing more), pushes code 3 for the
//    marked player (+632) when its AI has no code, then for the two role players (+644): code 10 with the role word
//    (+652) when they have no code, else they are remembered unless their code is 10. The support chain is built
//    and, for each of the three players of the roles record (+8) other than the key player whose code is 0 or 10:
//    when its mark (+20) is a remembered role player's, it takes that role (code 10 with the role word); otherwise,
//    with no code yet, it gets code 2 with its mark.
void team_event_step(uint32_t side, ContextPointer context) {
    const MatchContext ctx(context);
    // r8..r13, pr and 12 bytes of locals: a word (cursor, then index) and the two remembered role players.
    const GuestFrame frame(40);
    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    const int16_t phase = load<int16_t>(context_word(context, kCtxClockRecord) + kClockPhase);
    const uint32_t roles = context_word(context, kCtxRoles);
    if (phase == 6) {
        const uint32_t state = context_word(context, kCtxState);
        const uint32_t ai = ai_of(ctx, load<int32_t>(state + kStateFocus));
        const int32_t bias = load<int8_t>(ai + kAiTeamBias) + load<int8_t>(state + kStateFocusBias);
        const int32_t code = bias >= 2 ? 12 : 13;
        call_game(kQueuePush, load<uint32_t>(context_word(context, kCtxState) + kStateFocus), code, context);
        return;
    }

    for (const uint32_t step : kTeamSteps) call_game(step, team, context);

    const uint32_t code = load<uint32_t>(context_word(context, kCtxState) + kStateCode);
    if (code == 0 || code == 1 || code == 2 || code == 3) {
        call_game(kAssignPairRoles, roles, side, context);
    } else if (code == 6 || code == 7) {
        call_game(kAssignPairRolesLane, roles, side, context);
    } else if (code == 10) {
        return;
    } else if (code == 5 || code == 4 || code == 8 || code == 9) {
        if (load<int8_t>(ctx.world() + kWorldLaneFlag) != 0)
            call_game(kAssignPairRolesLane, roles, side, context);
        else
            call_game(kAssignPairRoles, roles, side, context);
    }

    if (load<int32_t>(team + kTeamMarked) != kNone) {
        if (load<uint8_t>(ai_of(ctx, load<int32_t>(team + kTeamMarked)) + kAiEventCode) == 0)
            call_game(kQueuePush, load<uint32_t>(team + kTeamMarked), 3, context);
    }

    const uint32_t remembered = frame[4];
    store<uint32_t>(frame[0], team + kTeamRoleWords);
    for (uint32_t offset = 0; offset < 8; offset += 4) {
        loop_back_edge(0x0C102FA0);
        store<int32_t>(remembered + offset, kNone);
        const int32_t player = load<int32_t>(team + kTeamRolePlayers + offset);
        if (player != kNone) {
            const uint8_t event = load<uint8_t>(ai_of(ctx, player) + kAiEventCode);
            if (event == 0)
                call_game(kQueuePushEx, player, 10, load<uint32_t>(load<uint32_t>(frame[0])), context);
            else if (event != 10)
                store<int32_t>(remembered + offset, player);
        }
        store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + 4);
    }

    call_game(kBuildSupportChain, roles, side, context);

    // The index lives in the frame word; it is stored before every test, the last one (3) included.
    const auto mark_player = [&](uint32_t slot) {
        const int32_t player = load<int32_t>(roles + 8 + slot);
        if (player == kNone) return;
        if (player == load<int32_t>(team + kTeamKeyPlayer)) return;
        const uint8_t event = load<uint8_t>(ai_of(ctx, player) + kAiEventCode);
        if (event != 0 && event != 10) return;
        for (uint32_t role = 0; role < 2; ++role) {
            loop_back_edge(0x0C10303C);
            if (load<int32_t>(remembered + 4 * role) == load<int32_t>(roles + 20 + slot)) {
                store<int32_t>(team + kTeamRolePlayers + 4 * role, player);
                call_game(kQueuePushEx, player, 10, load<uint32_t>(team + kTeamRoleWords + 4 * role), context);
                return;
            }
        }
        if (event == 0) call_game(kQueuePushEx, player, 2, load<uint32_t>(roles + 20 + slot), context);
    };
    for (int32_t index = 0;; index = load<int32_t>(frame[0]) + 1) {
        store<int32_t>(frame[0], index);
        if (index >= 3) break;
        loop_back_edge(0x0C102FFE);
        mark_player(4 * static_cast<uint32_t>(load<int32_t>(frame[0])));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B7DDA, player_event_queue_push_step, game::player::push_pending_codes_active)
VS2_GAME_FUNCTION(0x0C0B7EE8, player_event_queue_push_alt, game::player::push_pending_codes_all)
VS2_GAME_FUNCTION(0x0C102C64, player_dispatch_focus_decision_thunk, game::player::dispatch_focus_then_push)
VS2_GAME_FUNCTION(0x0C102C4E, player_dispatch_side_latch_676_thunk, game::player::dispatch_latch_then_push)
VS2_GAME_FUNCTION(0x0C102C98, player_event_push_offsets_1130, game::player::push_clock_codes)
VS2_GAME_FUNCTION(0x0C102E50, player_event_queue_push_codes, game::player::team_event_step)
