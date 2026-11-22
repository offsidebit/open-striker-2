// Small match routines that mainly hand work on to other game functions:
// a loop over the sprite layers, a countdown that plays a sound, a dispatch
// through a table of per-mode handlers and a table lookup by match phase.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {

// hud_clear_layer_flags: clears flag 4 of sprite layers 0..5.
void clear_layer_flags() {
    constexpr uint32_t kClearFlag4 = 0x0C122F0A;
    constexpr uint32_t kLayerCount = 6;
    GuestFrame frame(16);   // saved r11..r13 and pr
    for (uint32_t layer = 0; layer < kLayerCount; ++layer) call_game(kClearFlag4, layer);
}

// match_notify_active_object: when the byte at +8 of the object at 0C2E1F50's pointer is 1,
// hands that object to 0C0CBFAE.
void notify_active_object() {
    constexpr uint32_t kObjectPointer = 0x0C2E1F50, kStateByte = 8, kActive = 1;
    constexpr uint32_t kHandler = 0x0C0CBFAE;
    GuestFrame frame(8);    // saved pr and a local holding the pointer's address
    store<uint32_t>(frame[0], kObjectPointer);
    const uint32_t object = load<uint32_t>(kObjectPointer);
    if (load<uint8_t>(object + kStateByte) == kActive) call_game(kHandler, load<uint32_t>(kObjectPointer));
}

// match_countdown_sound: counts down the word at +0x20 of a record (when it is not
// zero) and plays sound effect 0x148 when it reaches zero.
void countdown_sound(uint32_t record) {
    constexpr uint32_t kCountdown = 0x20, kPlaySoundEffect = 0x0C11603E;
    constexpr uint32_t kEffect = 0x148;
    if (load<uint32_t>(record + kCountdown) == 0) return;
    const uint32_t remaining = load<uint32_t>(record + kCountdown) - 1;
    store<uint32_t>(record + kCountdown, remaining);
    if (remaining == 0) call_game(kPlaySoundEffect, kEffect);
}

// match_mode_jump_in_play: runs the handler of the current match phase (the
// s16 at +0x14 of the match state indexes a table of handlers at 0C13A0B0),
// then 0C0767FA, both on the same context.
void mode_jump_in_play(ContextPointer context) {
    constexpr uint32_t kHandlerTable = 0x0C13A0B0, kPhaseOffset = 0x14;
    constexpr uint32_t kAfterHandler = 0x0C0767FA;
    {
        GuestFrame frame(4);    // saved pr
        const int32_t phase = load<int16_t>(MatchContext(context).match_state() + kPhaseOffset);
        call_game(load<uint32_t>(kHandlerTable + 4 * static_cast<uint32_t>(phase)), context);
    }
    tail_call_game(kAfterHandler, context);
}

// match_phase_stat_code: a byte of the statistics block at 0C2DB4B4 chosen by the match
// phase (s16 at +8 of the match state): the bytes at +42 for phases 7 and 8,
// +26 for 12, none (0) for 4 and otherwise one of the bytes at +22 + 4 * (phase
// modulo 6).
int32_t phase_code(ContextPointer context) {
    constexpr uint32_t kStats = 0x0C2DB4B4;
    constexpr uint32_t kPhaseOffset = 8;
    constexpr uint32_t kByteA = 42, kByteB = 26, kTable = 22, kTableStride = 4;
    constexpr int32_t kModulus = 6;
    const int32_t phase = load<int16_t>(MatchContext(context).match_state() + kPhaseOffset);
    switch (phase) {
    case 7: case 8:
        return load<int8_t>(kStats + kByteA);
    case 12:
        return load<int8_t>(kStats + kByteB);
    case 4:
        return 0;
    default:
        break;
    }
    // The game's integer remainder helper: quotient and product through floats.
    const uint32_t quotient = op_ftrc(static_cast<float>(phase) / static_cast<float>(kModulus));
    const uint32_t product = op_ftrc(static_cast<float>(kModulus) * static_cast<float>(static_cast<int32_t>(quotient)));
    const uint32_t remainder = static_cast<uint32_t>(phase) - product;
    return load<int8_t>(kStats + kTable + kTableStride * remainder);
}

namespace {

constexpr uint32_t kPhaseOffset = 0x14;            // s16 of the match state: the current phase
constexpr uint32_t kAfterHandler = 0x0C0767FA;     // common routine run after a phase handler
constexpr uint32_t kGoldenGoalCheck = 0x0C0C7CC0;  // match_check_golden_goal

// Windows of the handler table 0C13A0A0.. (one per match phase, indexed by the step at +0x14).
constexpr uint32_t kIntroSteps = 0x0C13A0A0;           // phase 0: team set-up, intro countdown
constexpr uint32_t kKickoffSteps = 0x0C13A0A8;         // phase 1: restart, kick-off
constexpr uint32_t kSequenceASteps = 0x0C13A0B8;       // phase 3
constexpr uint32_t kSequenceBSteps = 0x0C13A0C0;       // phase 4
constexpr uint32_t kSequenceCSteps = 0x0C13A0C8;       // phase 5
constexpr uint32_t kSequenceESteps = 0x0C13A0D0;       // phase 6
constexpr uint32_t kSequenceDSteps = 0x0C13A0D8;       // phase 7
constexpr uint32_t kPreKickoffSteps = 0x0C13A0E8;      // phase 10: clock and score display, then phase 1
constexpr uint32_t kGoalSteps = 0x0C13A0F0;            // phase 11: goal bookkeeping, resume check
constexpr uint32_t kGoalReplaySteps = 0x0C13A0F8;      // phase 12: goal replay, players back in formation
constexpr uint32_t kPeriodEndSteps = 0x0C13A200;       // phase 20: half-time / time-up banner, statistics
constexpr uint32_t kChangeEndsSteps = 0x0C13A208;      // phase 21: sides switched, teams placed again
constexpr uint32_t kTeamRebuildSteps = 0x0C13A220;     // phase 23: teams formed again, then phase 0
constexpr uint32_t kTimeUpSteps = 0x0C13A264;          // phase 14: match_time_up_step, countdown
constexpr uint32_t kCompetitionEndSteps = 0x0C13A258;  // phase 27: prompt, then on to the competition's flow
constexpr uint32_t kShootoutSteps = 0x0C13A26C;        // phase 9: pk_shootout_*_step
constexpr uint32_t kResultSteps = 0x0C13A294;          // phase 15: result jingle, table, replays
constexpr uint32_t kNextGameSteps = 0x0C13A2A0;        // phase 16: countdown screen before the next game
constexpr uint32_t kSessionEndSteps = 0x0C13A2A8;      // phase 17: match end, scene switch

// Runs the handler of the current phase from a table of code addresses.
void run_phase_handler(ContextPointer context, uint32_t table) {
    const int32_t phase = load<int16_t>(MatchContext(context).match_state() + kPhaseOffset);
    call_game(load<uint32_t>(table + 4 * static_cast<uint32_t>(phase)), context);
}

}  // namespace

// match_mode_jump_*: the entries of the per-phase table at 0C13A030 (indexed by
// the match phase, s16 +0x10 of the match state; see match_set_play_phase), each
// named after its phase. They only run the step handler found in their window of
// the handler table, some of them followed by the golden-goal check and/or the
// common routine 0C0767FA.
void mode_jump_pre_kickoff(ContextPointer context) { run_phase_handler(context, kPreKickoffSteps); }
void mode_jump_goal_replay(ContextPointer context) { run_phase_handler(context, kGoalReplaySteps); }
void mode_jump_team_rebuild(ContextPointer context) { run_phase_handler(context, kTeamRebuildSteps); }
void mode_jump_time_up(ContextPointer context) { run_phase_handler(context, kTimeUpSteps); }
void mode_jump_next_game(ContextPointer context) { run_phase_handler(context, kNextGameSteps); }
void mode_jump_session_end(ContextPointer context) { run_phase_handler(context, kSessionEndSteps); }

void mode_jump_intro(ContextPointer context) {
    {
        GuestFrame frame(4);    // saved pr
        run_phase_handler(context, kIntroSteps);
    }
    tail_call_game(kAfterHandler, context);
}

void mode_jump_kickoff(ContextPointer context) {
    {
        GuestFrame frame(4);    // saved pr
        run_phase_handler(context, kKickoffSteps);
    }
    tail_call_game(kAfterHandler, context);
}

void mode_jump_goal(ContextPointer context) {
    {
        GuestFrame frame(4);    // saved pr
        run_phase_handler(context, kGoalSteps);
    }
    tail_call_game(kAfterHandler, context);
}

// The same with the golden-goal check between the handler and the common routine.
void mode_jump_checked(ContextPointer context, uint32_t table) {
    {
        GuestFrame frame(4);   // saved pr
        run_phase_handler(context, table);
        call_game(kGoldenGoalCheck, context);
    }
    tail_call_game(kAfterHandler, context);
}

void mode_jump_sequence_a(ContextPointer context) { mode_jump_checked(context, kSequenceASteps); }
void mode_jump_sequence_b(ContextPointer context) { mode_jump_checked(context, kSequenceBSteps); }
void mode_jump_sequence_c(ContextPointer context) { mode_jump_checked(context, kSequenceCSteps); }
void mode_jump_sequence_e(ContextPointer context) { mode_jump_checked(context, kSequenceESteps); }
void mode_jump_sequence_d(ContextPointer context) { mode_jump_checked(context, kSequenceDSteps); }

// match_call_action_code_1: calls 0C113202 with 1.
void call_action_code_1() { tail_call_game(0x0C113202, 1u); }

// hud_reset_slot_4 / hud_reset_slot_4_alias: reset HUD slot 4 through 0C0ECB9C.
void reset_hud_slot_4() { tail_call_game(0x0C0ECB9C, 4u); }

// team_stat_clear_all: zeroes the 400-byte team statistics table at 0C2E65BC.
void team_stat_clear_all() {
    constexpr uint32_t kMemFillWords = 0x0C10CD8E, kTeamStats = 0x0C2E65BC, kTableBytes = 400;
    tail_call_game(kMemFillWords, kTeamStats, 0u, kTableBytes);
}

// match_slot_timing_ready: whether the timing check (slot_timing_check) for threshold 9
// comes out as exactly 1.
int32_t slot_timing_ready(ContextPointer context, uint32_t index) {
    constexpr uint32_t kSlotTimingCheck = 0x0C0AB4B4;
    constexpr uint32_t kSelector = 9;
    GuestFrame frame(4);    // saved pr
    return call_game<int32_t>(kSlotTimingCheck, context, index, kSelector) == 1;
}

// match_init_both_slot_records: initialises both side records (init_slot_record 0 and 1).
void init_both_slot_records(ContextPointer context) {
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A, kSideCount = 2;
    GuestFrame frame(12);   // saved r12, r13 and pr
    for (uint32_t side = 0; side < kSideCount; ++side) call_game(kInitSlotRecord, context, side);
}

// match_current_slot_flag_bit8 / match_current_slot_flag_bit6: whether the current slot (signed byte at +10 of
// the match record) has bit 8 (0x100) / bit 6 (0x40) of its flags set, through
// player_get_flag_bit8 / player_get_flag_bit6.
int32_t current_slot_flag_bit8(ContextPointer context) {
    constexpr uint32_t kGetFlagBit8 = 0x0C0ABB5C;
    GuestFrame frame(4);    // saved pr
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(MatchRecord(context).current_slot()));
    return call_game<uint32_t>(kGetFlagBit8, context, slot) != 0;
}

int32_t current_slot_flag_bit6(ContextPointer context) {
    constexpr uint32_t kGetFlagBit6 = 0x0C0ABB74;
    GuestFrame frame(4);    // saved pr
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(MatchRecord(context).current_slot()));
    return call_game<uint32_t>(kGetFlagBit6, context, slot) != 0;
}

// match_dispatch_state: runs the handler of the current match state (table at
// 0C134590, indexed by the s16 at +10 of the match state), the kickoff check
// when the state's field at +4 is 3, and then the routine at 0C0ABCF4.
void dispatch_state(ContextPointer context) {
    constexpr uint32_t kHandlers = 0x0C134590, kStateOffset = 10, kFieldOffset = 4;
    constexpr uint32_t kKickoffCheck = 0x0C09A794, kFinish = 0x0C0ABCF4;
    constexpr int16_t kKickoffField = 3;
    const MatchContext controller(context);
    {
        // The saved return address: handlers keep addresses of their own stack locals in game records, so they
        // must run at the original's stack depth.
        GuestFrame frame(4);
        const int32_t state = load<int16_t>(controller.match_state() + kStateOffset);
        call_game(load<uint32_t>(kHandlers + 4 * static_cast<uint32_t>(state)), context);
        if (load<int16_t>(controller.match_state() + kFieldOffset) == kKickoffField) call_game(kKickoffCheck, context);
    }
    tail_call_game(kFinish, context);
}

// match_reset_message_record: resets a small record (90 in two words, the rest cleared, -2
// in the word at +0x18) after a call to 0C0948D8 with the word at 0C2E2060.
void reset_message_record(uint32_t record) {
    constexpr uint32_t kMessageSource = 0x0C2E2060, kSendMessage = 0x0C0948D8;
    constexpr uint32_t kInitial = 90;
    GuestFrame frame(8);    // saved r13 and pr
    call_game(kSendMessage, load<uint32_t>(kMessageSource));
    store<uint32_t>(record + 12, kInitial);
    store<uint32_t>(record + 16, kInitial);
    store<uint32_t>(record + 20, 0);
    store<uint32_t>(record + 4, 0);
    store<int32_t>(record + 24, -2);
    store<uint32_t>(record, 0);
}

// menu_substate_call_timer: runs the handler of the state's field at +6 (table
// at 0C1351DC), then counts the word at +0x18 of the state up to 255.
void substate_call_timer(ContextPointer context) {
    constexpr uint32_t kHandlers = 0x0C1351DC, kFieldOffset = 6, kTimer = 24;
    constexpr int32_t kTimerLimit = 255;
    const MatchContext controller(context);
    GuestFrame frame(4);    // saved pr
    const int32_t field = load<int16_t>(controller.match_state() + kFieldOffset);
    call_game(load<uint32_t>(kHandlers + 4 * static_cast<uint32_t>(field)), context);
    const uint32_t state = controller.match_state();
    const int32_t timer = load<int32_t>(state + kTimer) + 1;
    store<int32_t>(state + kTimer, timer);
    if (timer > kTimerLimit) store<int32_t>(controller.match_state() + kTimer, kTimerLimit);
}

// match_set_play_phase: moves the match state to `phase` (0 when it is 28
// or more, unsigned), remembering the old one, clears the sub-phase, marks
// the word at +0x24 as unset and goes on with 0C093F68 for the word at
// 0C2E208C.
void set_play_phase(ContextPointer context, uint32_t phase) {
    constexpr uint32_t kPhase = 16, kPreviousPhase = 18, kSubPhase = 20, kUnsetWord = 36;
    constexpr uint32_t kPhaseCount = 28, kNextStep = 0x0C093F68, kNextArgument = 0x0C2E208C;
    const MatchContext controller(context);
    const uint32_t state = controller.match_state();
    store<uint16_t>(state + kPreviousPhase, static_cast<uint16_t>(load<int16_t>(state + kPhase)));
    store<uint16_t>(controller.match_state() + kPhase, phase >= kPhaseCount ? 0 : static_cast<uint16_t>(phase));
    store<uint16_t>(controller.match_state() + kSubPhase, 0);
    store<int32_t>(controller.match_state() + kUnsetWord, -1);
    tail_call_game(kNextStep, context, load<uint32_t>(kNextArgument));
}

// goal_net_reset: updates the four goal-net animation slots (0C0CB01E for
// each word of the table at 0C2DDFD0) and clears the two goal-net words.
void goal_net_reset() {
    constexpr uint32_t kSlotWords = 0x0C2DDFD0, kSlotCount = 4, kUpdateSlot = 0x0C0CB01E;
    constexpr uint32_t kCleared = 0x0C2DDF48, kFlag = 0x0C2DDF50;
    GuestFrame frame(12);   // saved r12, r13 and pr
    for (uint32_t i = 0; i < kSlotCount; ++i) call_game(kUpdateSlot, load<uint32_t>(kSlotWords + 4 * i));
    store<uint32_t>(kFlag, 0);
    store<uint32_t>(kCleared, 0);
}

// match_send_event_message: when the message word found through the record (+0x24 table of
// 12-byte entries indexed by +0x1C, word at +8) is not zero, plays it as a
// sound effect.
void send_event_message(uint32_t record) {
    constexpr uint32_t kTable = 36, kIndex = 28, kEntrySize = 12, kMessageOffset = 8;
    constexpr uint32_t kPlaySoundEffect = 0x0C11603E;
    const uint32_t entry = load<uint32_t>(record + kTable) + kEntrySize * load<uint32_t>(record + kIndex);
    const uint32_t message = load<uint32_t>(entry + kMessageOffset);
    if (message != 0) call_game(kPlaySoundEffect, message);
}

// match_mode_jump_timed_restart (phase 8, entry 4 of the mode table at 0C13A040): runs the current step of the window
// at 0C13A0E0 (the s16 at +0x14 of the match state), then the golden-goal check and, as a tail call, 0C0767FA.
void mode_jump_timed_restart(ContextPointer context) {
    constexpr uint32_t kHandlerTable = 0x0C13A0E0, kPhaseOffset = 0x14;
    constexpr uint32_t kCheckGoldenGoal = 0x0C0C7CC0;   // match_check_golden_goal()
    constexpr uint32_t kAfterHandler = 0x0C0767FA;
    {
        GuestFrame frame(4);    // saved pr
        const int32_t phase = load<int16_t>(MatchContext(context).match_state() + kPhaseOffset);
        call_game(load<uint32_t>(kHandlerTable + 4 * static_cast<uint32_t>(phase)));
        call_game(kCheckGoldenGoal);
    }
    tail_call_game(kAfterHandler);
}

namespace {

// The handler of the current phase from a table of code addresses, for a tail jump.
uint32_t phase_handler(ContextPointer context, uint32_t table) {
    const int32_t phase = load<int16_t>(MatchContext(context).match_state() + kPhaseOffset);
    return load<uint32_t>(table + 4 * static_cast<uint32_t>(phase));
}

}  // namespace

// match_mode_jump_period_end, match_mode_jump_change_ends, match_mode_jump_competition_end (phases 20, 21 and 27,
// entries of the mode table from 0C13A080): jump to the handler of the current phase in the windows at 0C13A200,
// 0C13A208 and 0C13A258.
void mode_jump_period_end(ContextPointer context) { tail_call_game(phase_handler(context, kPeriodEndSteps)); }
void mode_jump_change_ends(ContextPointer context) { tail_call_game(phase_handler(context, kChangeEndsSteps)); }
void mode_jump_competition_end(ContextPointer context) { tail_call_game(phase_handler(context, kCompetitionEndSteps)); }

// match_mode_jump_penalty_shootout (phase 9, entry 5 of the mode table at 0C13A040): runs the handler of the current
// phase in the window at 0C13A26C, then the common routine 0C0767FA as a tail call.
void mode_jump_penalty_shootout(ContextPointer context) {
    {
        GuestFrame frame(4);    // saved pr
        call_game(phase_handler(context, kShootoutSteps));
    }
    tail_call_game(kAfterHandler);
}

// match_mode_jump_result (phase 15, entry 11 of the mode table at 0C13A040): the same with the window at 0C13A294.
void mode_jump_result(ContextPointer context) {
    {
        GuestFrame frame(4);    // saved pr
        call_game(phase_handler(context, kResultSteps));
    }
    tail_call_game(kAfterHandler);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E8BD0, hud_clear_layer_flags, game::match::clear_layer_flags)
VS2_GAME_FUNCTION(0x0C071946, match_notify_active_object, game::match::notify_active_object)
VS2_GAME_FUNCTION(0x0C0944B4, match_countdown_sound, game::match::countdown_sound)
VS2_GAME_FUNCTION(0x0C0BF374, match_mode_jump_in_play, game::match::mode_jump_in_play)
VS2_GAME_FUNCTION(0x0C113164, match_phase_stat_code, game::match::phase_code)
VS2_GAME_FUNCTION(0x0C0C0A56, match_mode_jump_pre_kickoff, game::match::mode_jump_pre_kickoff)
VS2_GAME_FUNCTION(0x0C0C13A0, match_mode_jump_goal_replay, game::match::mode_jump_goal_replay)
VS2_GAME_FUNCTION(0x0C0C4164, match_mode_jump_team_rebuild, game::match::mode_jump_team_rebuild)
VS2_GAME_FUNCTION(0x0C0C59E4, match_mode_jump_time_up, game::match::mode_jump_time_up)
VS2_GAME_FUNCTION(0x0C0C708E, match_mode_jump_next_game, game::match::mode_jump_next_game)
VS2_GAME_FUNCTION(0x0C0C74AE, match_mode_jump_session_end, game::match::mode_jump_session_end)
VS2_GAME_FUNCTION(0x0C0BE382, match_mode_jump_intro, game::match::mode_jump_intro)
VS2_GAME_FUNCTION(0x0C0BEE46, match_mode_jump_kickoff, game::match::mode_jump_kickoff)
VS2_GAME_FUNCTION(0x0C0C0DBC, match_mode_jump_goal, game::match::mode_jump_goal)
VS2_GAME_FUNCTION(0x0C0BFAA4, match_mode_jump_sequence_a, game::match::mode_jump_sequence_a)
VS2_GAME_FUNCTION(0x0C0BFC0E, match_mode_jump_sequence_b, game::match::mode_jump_sequence_b)
VS2_GAME_FUNCTION(0x0C0BFDCE, match_mode_jump_sequence_c, game::match::mode_jump_sequence_c)
VS2_GAME_FUNCTION(0x0C0C000A, match_mode_jump_sequence_e, game::match::mode_jump_sequence_e)
VS2_GAME_FUNCTION(0x0C0C06D4, match_mode_jump_sequence_d, game::match::mode_jump_sequence_d)
VS2_GAME_FUNCTION(0x0C0BF41C, match_call_action_code_1, game::match::call_action_code_1)
VS2_GAME_FUNCTION(0x0C107748, hud_reset_slot_4, game::match::reset_hud_slot_4)
VS2_GAME_FUNCTION(0x0C10874E, hud_reset_slot_4_alias, game::match::reset_hud_slot_4)
VS2_GAME_FUNCTION(0x0C0E8926, team_stat_clear_all, game::match::team_stat_clear_all)
VS2_GAME_FUNCTION(0x0C0AB478, match_slot_timing_ready, game::match::slot_timing_ready)
VS2_GAME_FUNCTION(0x0C0ABC1E, match_init_both_slot_records, game::match::init_both_slot_records)
VS2_GAME_FUNCTION(0x0C0AD5D8, match_current_slot_flag_bit8, game::match::current_slot_flag_bit8)
VS2_GAME_FUNCTION(0x0C0AD5F6, match_current_slot_flag_bit6, game::match::current_slot_flag_bit6)
VS2_GAME_FUNCTION(0x0C0975EC, match_dispatch_state, game::match::dispatch_state)
VS2_GAME_FUNCTION(0x0C09491E, match_reset_message_record, game::match::reset_message_record)
VS2_GAME_FUNCTION(0x0C0A7864, menu_substate_call_timer, game::match::substate_call_timer)
VS2_GAME_FUNCTION(0x0C0BD8FA, match_set_play_phase, game::match::set_play_phase)
VS2_GAME_FUNCTION(0x0C0CB07C, goal_net_reset, game::match::goal_net_reset)
VS2_GAME_FUNCTION(0x0C0948D8, match_send_event_message, game::match::send_event_message)
VS2_GAME_FUNCTION(0x0C0C0904, match_mode_jump_timed_restart, game::match::mode_jump_timed_restart)
VS2_GAME_FUNCTION(0x0C0C3692, match_mode_jump_period_end, game::match::mode_jump_period_end)
VS2_GAME_FUNCTION(0x0C0C3A54, match_mode_jump_change_ends, game::match::mode_jump_change_ends)
VS2_GAME_FUNCTION(0x0C0C580C, match_mode_jump_competition_end, game::match::mode_jump_competition_end)
VS2_GAME_FUNCTION(0x0C0C61F2, match_mode_jump_penalty_shootout, game::match::mode_jump_penalty_shootout)
VS2_GAME_FUNCTION(0x0C0C6C74, match_mode_jump_result, game::match::mode_jump_result)
