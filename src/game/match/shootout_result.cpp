// The last step of a penalty shootout: the result is reported and announced, a countdown runs, and at its end the
// result is settled - counted in the statistics, entered in the competition, and the match moved on - much as
// match_time_up_countdown does after normal time.
//
// The shootout's outcome is the byte +125 of the controller's +0x18 record: 0 while level, 1 or 2 for the winning
// side. The match state is the controller's +0x34 record (s16 +0x08 match mode, s16 +0x10 phase, s32 +0x20 step
// timer); the match record the controller's +0x0C, with its two sides' 0x24-byte slot records from +0x24.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/controller_fields.h"

namespace vs2::game::match {
namespace {

// Match state fields.
constexpr uint32_t kStateMode = 0x08;        // s16 match mode (0: no competition)
constexpr uint32_t kStatePhase = 0x10;       // s16
constexpr uint32_t kStateTimer = 0x20;       // s32 step timer
constexpr uint32_t kStateWord80 = 80;        // s32, set to 6 after a goalless level game in record mode 1

// Match record fields.
constexpr uint32_t kRecordMode = 8;          // u8
constexpr uint32_t kRecordCurrentSide = 10;  // s8
constexpr uint32_t kRecordRound = 11;        // u8
constexpr uint32_t kRecordLevelFlag = 32;    // u8, set to 1 for a level result
constexpr uint32_t kRecordSlots = 0x24, kSlotSize = 0x24;
constexpr uint32_t kSlotByte6 = 6, kSlotTeam = 8, kSlotGoals = 14, kSlotControlled = 24;   // s8 each

// The controller's +0x18 record.
constexpr uint32_t kShootoutWinner = 125;    // s8: 0 level, 1 first side, 2 second side
constexpr uint32_t kTeamPair = 140;          // two words handed to team_stat_set_01

// Game functions.
constexpr uint32_t kReportResult = 0x0C0C67FC;        // pk_shootout_report_result(), reads r7 and r14
constexpr uint32_t kSpriteAlloc = 0x0C122798;         // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kSpriteFreeAt = 0x0C12287C;        // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kPlaySoundB = 0x0C116052;          // snd_play_se_command_3(effect)
constexpr uint32_t kNoopWithStackArgument = 0x0C116BE4;   // hud_panel_slots_hook_noop(a, b, c, d, [e])
constexpr uint32_t kNoop = 0x0C116C30;                // pk_shootout_result_hook_noop(a, b, c)
constexpr uint32_t kTeamStatsPanel = 0x0C0EB610;      // hud_draw_team_stats_panel(row, a, b, c, [x], [y])
constexpr uint32_t kOptionsPanel = 0x0C0EBBB4;        // hud_draw_options_panel()
constexpr uint32_t kShowResultBanner = 0x0C0E9B94;    // hud_show_result_banner()
constexpr uint32_t kMotionUpdate = 0x0C0B9DA8;        // motion_record_update_state(record)
constexpr uint32_t kStripHook = 0x0C0EC074;           // sub_0c0ec074()
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;       // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kResetMatchVars = 0x0C11904C;      // match_reset_vars(clear)
constexpr uint32_t kCountLevelGame = 0x0C076BB0;      // sub_0c076bb0(team, team)
constexpr uint32_t kCountWin = 0x0C076C5C;            // stat_count_pair(winner team, loser team)
constexpr uint32_t kEnterPhase27IfMode = 0x0C0845BC;  // match_enter_phase_27_if_mode() -> 1 when it moved on
constexpr uint32_t kLevelSessionStep = 0x0C0AC19C;    // sub_0c0ac19c()
constexpr uint32_t kSetPhase = 0x0C0BD8FA;            // match_set_play_phase(phase)
constexpr uint32_t kCloseSideSession = 0x0C0ABFB4;    // match_close_side_session(side)
constexpr uint32_t kCloseSideGame = 0x0C0ABF14;       // match_close_current_side_game(side)
constexpr uint32_t kTeamStatSet01 = 0x0C0E8820;       // team_stat_set_01(a, b)
constexpr uint32_t kStoreBracketEntry = 0x0C1096D0;   // competition_store_bracket_entry(competition)
constexpr uint32_t kPlayerSetState = 0x0C076ED4;      // player_set_state(record, state)
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;     // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kPanelClearSlots = 0x0C09AA56;     // hud_panel_clear_slots(value)

// Globals.
constexpr uint32_t kStatsRow = 0x0C2E674C, kStatsFirst = 0x0C2E674D, kStatsSecond = 0x0C2E674E;   // u8 each
constexpr uint32_t kLevelLabelSize = 0x0C1A70BE;     // frame entry: u8 +4 width, u8 +5 height
constexpr uint32_t kTimerCopy = 0x0C2E4730;
constexpr uint32_t kCompetitionPointer = 0x0C2E4B74;
constexpr uint32_t kNextWindowEntry = 0x0C13A288;    // handed to the empty stub
constexpr uint32_t kLastScorer = 0x0C2E4700;         // s32 (-2 for none)
constexpr uint32_t kDecidingScorer = 0x0C2E46FC;
constexpr uint32_t kPanelValue = 0x0C2E4974;

constexpr int16_t kQuietMode = 6;
constexpr uint32_t kLabelFrame = 19377;
constexpr uint32_t kPhaseWin = 15, kPhaseLastRound = 13, kPhaseNextGame = 16, kPhaseNextSession = 17;

uint32_t match_state(ContextPointer context) {
    return load<uint32_t>(context.address + controller_fields::kMatchState);
}
uint32_t match_record(ContextPointer context) {
    return load<uint32_t>(context.address + controller_fields::kMatchRecord);
}
uint32_t flagged_record(ContextPointer context) {
    return load<uint32_t>(context.address + controller_fields::kFlaggedState);
}
int16_t match_mode(ContextPointer context) { return load<int16_t>(match_state(context) + kStateMode); }
int32_t step_timer(ContextPointer context) { return load<int32_t>(match_state(context) + kStateTimer); }
void set_step_timer(ContextPointer context, int32_t ticks) {
    store<int32_t>(match_state(context) + kStateTimer, ticks);
}
int8_t shootout_winner(ContextPointer context) { return load<int8_t>(flagged_record(context) + kShootoutWinner); }

uint32_t slot(uint32_t record, uint32_t index) { return record + kRecordSlots + kSlotSize * index; }
uint32_t team_argument(uint32_t record, uint32_t side) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(slot(record, side) + kSlotTeam)));
}
bool controlled(uint32_t record, uint32_t side) { return load<int8_t>(slot(record, side) + kSlotControlled) != 0; }

void draw_team_stats(uint32_t x, uint32_t y, uint32_t last) {
    PushedWords position{y, x};
    call_game(kTeamStatsPanel, load<uint8_t>(kStatsRow), load<uint8_t>(kStatsFirst), load<uint8_t>(kStatsSecond), last);
}

// The label (frame 19377) centred in an 80 x 60 grid (unit not established) on layer 0: placed or removed.
void centred_label(uint32_t routine) {
    const int32_t width = load<uint8_t>(kLevelLabelSize + 4);
    const int32_t height = load<uint8_t>(kLevelLabelSize + 5);
    call_game(routine, 0, static_cast<uint32_t>((80 - width) / 2), static_cast<uint32_t>((60 - height) / 2),
              kLabelFrame);
}

// Timer at 100: the result is reported; a level result shows the label, plays the jingle and (outside the match
// modes) the statistics panel at (62, 10), a decided one the result banner.
void report_result(ContextPointer context) {
    set_step_timer(context, 99);
    // No arguments: pk_shootout_report_result reads the r7 this step was entered with, which is still there.
    call_game(kReportResult);
    if (shootout_winner(context) == 0) {
        constexpr uint32_t kLevelJingle = 93;
        centred_label(kSpriteAlloc);
        call_game(kPlaySoundB, kLevelJingle);
        {
            PushedWords fifth{0};
            call_game(kNoopWithStackArgument, 56, 6, 60, 30);
        }
        if (match_mode(context) == 0) draw_team_stats(62, 10, 2);
        store<int32_t>(kTimerCopy, step_timer(context));
    } else {
        constexpr uint32_t kWinJingle = 90;
        call_game(kShowResultBanner);
        call_game(kPlaySoundB, kWinJingle);
    }
    call_game(kMotionUpdate, load<uint32_t>(context.address + controller_fields::kMotionRecord));
}

// Phase 15 with a 65-tick timer and state 13 for the controller's +0x1C record.
void enter_win_phase(ContextPointer context) {
    call_game(kSetPhase, kPhaseWin);
    set_step_timer(context, 65);
    call_game(kPlayerSetState, load<uint32_t>(context.address + controller_fields::kMotionRecord), 13);
}

void close_session_and_continue(ContextPointer context) {
    call_game(kCloseSideSession,
              static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(match_record(context) + kRecordCurrentSide))));
    call_game(kSetPhase, kPhaseNextSession);
}

// The statistics panel and options again, with 300 ticks to choose.
void show_statistics_and_options(ContextPointer context) {
    for (const uint32_t layer : {0u, 1u, 2u, 3u, 5u}) call_game(kClearLayerFlag0, layer);
    draw_team_stats(38, 18, 0);
    call_game(kOptionsPanel);
    set_step_timer(context, 300);
}

// After phase 27 was declined or entered: in a match mode other than 6 the statistics and options come back.
void after_phase_27(ContextPointer context, uint32_t moved) {
    if (moved == 0) return close_session_and_continue(context);
    if (match_mode(context) == kQuietMode) return;
    show_statistics_and_options(context);
}

// Outside the match modes: the last-round phase after round 4, else the next game.
void move_on_outside_modes(ContextPointer context) {
    if (load<uint8_t>(match_record(context) + kRecordRound) == 4) {
        call_game(kCloseSideGame, 1);
        set_step_timer(context, 16);
        call_game(kSetPhase, kPhaseLastRound);
        return;
    }
    call_game(kSetPhase, kPhaseNextGame);
}

void move_on_undecided(ContextPointer context) {
    if (match_mode(context) != 0) return after_phase_27(context, call_game<uint32_t>(kEnterPhase27IfMode));
    move_on_outside_modes(context);
}

void settle_level(ContextPointer context) {
    centred_label(kSpriteFreeAt);
    store<uint8_t>(match_record(context) + kRecordLevelFlag, 1);
    {
        const uint32_t record = match_record(context);
        call_game(kCountLevelGame, team_argument(record, 0), team_argument(record, 1));
    }
    if (load<uint8_t>(match_record(context) + kRecordMode) != 1) return move_on_undecided(context);
    {
        const uint32_t record = match_record(context);
        if (load<int8_t>(slot(record, 0) + kSlotGoals) == 0) {
            const uint32_t current = static_cast<uint32_t>(load<int8_t>(record + kRecordCurrentSide));
            if (load<int8_t>(slot(record, current) + kSlotByte6) == 0) {
                store<int32_t>(match_state(context) + kStateWord80, 6);
            }
        }
    }
    if (call_game<uint32_t>(kEnterPhase27IfMode) != 0) {
        if (match_mode(context) != kQuietMode) show_statistics_and_options(context);
        return;
    }
    call_game(kLevelSessionStep);
    call_game(kSetPhase, kPhaseNextSession);
}

void settle_win(ContextPointer context) {
    constexpr int8_t kFirstSide = 1, kSecondSide = 2;
    {
        const uint32_t record = match_record(context);
        if (static_cast<uint8_t>(shootout_winner(context)) == kSecondSide) {
            call_game(kCountWin, team_argument(record, 1), team_argument(record, 0));
        } else {
            call_game(kCountWin, team_argument(record, 0), team_argument(record, 1));
        }
    }
    if (load<uint8_t>(match_record(context) + kRecordMode) == 1) {
        call_game(kCloseSideSession, static_cast<uint8_t>(shootout_winner(context)) == kSecondSide ? 0u : 1u);
        return enter_win_phase(context);
    }
    const uint8_t winner = static_cast<uint8_t>(shootout_winner(context));
    const uint32_t record = match_record(context);
    const bool controlledWin =
        (controlled(record, 0) && winner == kFirstSide) || (controlled(record, 1) && winner == kSecondSide);
    if (!controlledWin) {
        if (match_mode(context) != 0) return after_phase_27(context, call_game<uint32_t>(kEnterPhase27IfMode));
        return move_on_outside_modes(context);
    }
    const uint32_t pair = flagged_record(context) + kTeamPair;
    call_game(kTeamStatSet01, load<uint32_t>(pair), load<uint32_t>(pair + 4));
    call_game(kStoreBracketEntry, load<uint32_t>(kCompetitionPointer));
    call_game(kCloseSideGame, 0);
    enter_win_phase(context);
}

// Once phase 15 or 13 is entered, the last scorer (if any) becomes the deciding one.
void keep_deciding_scorer(ContextPointer context) {
    constexpr int32_t kNoScorer = -2;
    const int32_t scorer = load<int32_t>(kLastScorer);
    if (scorer == kNoScorer) return;
    if (load<int16_t>(match_state(context) + kStatePhase) == static_cast<int16_t>(kPhaseWin) ||
        load<int16_t>(match_state(context) + kStatePhase) == static_cast<int16_t>(kPhaseLastRound)) {
        store<int32_t>(kDecidingScorer, scorer);
    }
}

}  // namespace

// pk_shootout_result_step: shootout step 6 (see the top of the file). Ends with a tail call of hud_panel_clear_slots.
void shootout_result_step(ContextPointer context) {
    {
        GuestFrame frame(36);   // r11..r13, pr and 20 bytes of locals
        constexpr int32_t kReportTick = 100, kStripEnd = 99;
        if (step_timer(context) == kReportTick) report_result(context);
        if (shootout_winner(context) != 0) call_game(kShowResultBanner);
        if (step_timer(context) < kStripEnd && shootout_winner(context) == 0 && match_mode(context) != kQuietMode &&
            match_mode(context) == 0) {
            call_game(kStripHook);
        }
        const int32_t ticks = step_timer(context);
        set_step_timer(context, ticks - 1);
        if (ticks <= 0) {
            call_game(kSetStateBytes, 2, 0, 0, 0);
            call_game(kResetMatchVars, 0);
            if (shootout_winner(context) == 0)
                settle_level(context);
            else
                settle_win(context);
            call_game(kNoop, 22, 2, kNextWindowEntry);
            keep_deciding_scorer(context);
        }
    }
    tail_call_game(kPanelClearSlots, load<uint32_t>(kPanelValue));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C6880, pk_shootout_result_step, game::match::shootout_result_step)
