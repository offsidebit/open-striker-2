// The countdown that follows the "time up" moment (match_time_up_step sets its step timer to 380, 290 or 190): every
// frame it plays the result jingle and shows the team statistics panel at fixed ticks, counts the timer down - a
// button press may cut it short in the match modes - and when the timer reaches zero it settles the result: the
// competition record of the match mode gets the score, the statistics count the game, and the match moves on to the
// phase that follows a level score or a win.
//
// The match state is the controller's +0x34 record (s16 +0x08 match mode, s16 +0x10 phase, s32 +0x20 step timer,
// s32 +0x50 and +0x54 two words of the side selection); the match record is the controller's +0x0C, with its two
// sides' 0x24-byte slot records from +0x24 (u8 +0x0E goals, s8 +0x08 team, s8 +0x18 non-zero for a side a player
// controls).
#include <cstdint>
#include <utility>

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
constexpr uint32_t kStateSwapSides = 84;     // s32: 1 when the first pad plays the second side

// Match record fields.
constexpr uint32_t kRecordMode = 8;          // u8
constexpr uint32_t kRecordKind = 9;          // u8, 2 picks the second jingle and the result banner
constexpr uint32_t kRecordCurrentSide = 10;  // s8
constexpr uint32_t kRecordRound = 11;        // u8
constexpr uint32_t kRecordLevelFlag = 32;    // u8, set to 1 for a level score
constexpr uint32_t kRecordSlots = 0x24;      // slot records, 0x24 bytes each
constexpr uint32_t kSlotSize = 0x24;
constexpr uint32_t kSlotByte6 = 6;           // s8
constexpr uint32_t kSlotTeam = 8;            // s8
constexpr uint32_t kSlotGoals = 14;          // s8 (a counter capped at 99)
constexpr uint32_t kSlotControlled = 24;     // s8, non-zero while a player controls the side

// Game functions.
constexpr uint32_t kModeSettingA = 0x0C1130EE;        // match_mode_setting_column3() -> u8
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;     // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kTeamStatsPanel = 0x0C0EB610;      // hud_draw_team_stats_panel(row, a, b, c, [x], [y])
constexpr uint32_t kOptionsPanel = 0x0C0EBBB4;        // hud_draw_options_panel()
constexpr uint32_t kLevelTickHook = 0x0C0EB0FC;       // sub_0c0eb0fc()
constexpr uint32_t kStripHook = 0x0C0EC074;           // sub_0c0ec074()
constexpr uint32_t kPlaySoundA = 0x0C11603E;          // snd_play_se_command_2(effect)
constexpr uint32_t kPlaySoundB = 0x0C116052;          // snd_play_se_command_3(effect)
constexpr uint32_t kShowResultBanner = 0x0C0E9B94;    // hud_show_result_banner()
constexpr uint32_t kClearCentredBox = 0x0C0EAFF4;     // hud_clear_centred_box()
constexpr uint32_t kScreenFadeReset = 0x0C08F618;     // screen_fade_reset()
constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;     // screen_fade_start(kind, frames)
constexpr uint32_t kOptionMarker = 0x0C0EBDD8;        // hud_draw_option_marker()
constexpr uint32_t kButtonFree = 0x0C1157E0;          // input_button_4_free(pad) -> non-zero when pressed
constexpr uint32_t kResetMatchVars = 0x0C11904C;      // match_reset_vars(clear)
constexpr uint32_t kClearCornerBox = 0x0C0EB0C2;      // hud_clear_corner_box()
constexpr uint32_t kStoreSessionResult = 0x0C0835C6;  // sub_0c0835c6(record, first goals, second goals)
constexpr uint32_t kStoreGroupResult = 0x0C08AF46;    // tournament_store_pairing_result(record, first, second)
constexpr uint32_t kStoreKnockoutResult = 0x0C087F78; // sub_0c087f78(record, first goals, second goals)
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;       // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kSpriteFreeAt = 0x0C12287C;        // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kSetPhase = 0x0C0BD8FA;            // match_set_play_phase(phase)
constexpr uint32_t kEnterPhase27IfMode = 0x0C0845BC;  // match_enter_phase_27_if_mode() -> 1 when it moved on
constexpr uint32_t kCountLevelGame = 0x0C076BB0;      // sub_0c076bb0(team, team)
constexpr uint32_t kLevelSessionStep = 0x0C0AC19C;    // sub_0c0ac19c()
constexpr uint32_t kCountWin = 0x0C076C5C;            // stat_count_pair(winner team, loser team)
constexpr uint32_t kCloseSideSession = 0x0C0ABFB4;    // match_close_side_session(side)
constexpr uint32_t kStoreBracketEntry = 0x0C1096D0;   // competition_store_bracket_entry(competition)
constexpr uint32_t kCloseSideGame = 0x0C0ABF14;       // match_close_current_side_game(side)
constexpr uint32_t kPlayerSetState = 0x0C076ED4;      // player_set_state(record, state)
constexpr uint32_t kPanelClearSlots = 0x0C09AA56;     // hud_panel_clear_slots(value)

// Globals.
constexpr uint32_t kStatsRow = 0x0C2E674C, kStatsFirst = 0x0C2E674D, kStatsSecond = 0x0C2E674E;   // u8 each
constexpr uint32_t kFadeDelay = 0x0C2E1F88;              // screen fade block +4: s32 frames before the fade starts
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;   // competition record of match mode 3
constexpr uint32_t kGroupRecordPointer = 0x0C2DB3D8;     // competition record of match mode 1
constexpr uint32_t kKnockoutRecordPointer = 0x0C2DB094;  // competition record of match modes 2 and 12
constexpr uint32_t kCompetitionPointer = 0x0C2E4B74;
constexpr uint32_t kLevelLabelSize = 0x0C1A70BE;         // frame entry: u8 +4 width, u8 +5 height
constexpr uint32_t kLastScorer = 0x0C2E4700;             // s32 (-2 for none)
constexpr uint32_t kDecidingScorer = 0x0C2E46FC;         // s32, the last scorer kept when the match is decided
constexpr uint32_t kPanelValue = 0x0C2E4974;             // u32 handed to the slot-rect and panel calls

// Ticks of the step timer.
constexpr int32_t kModeLevelCue = 380, kModeStatsTick = 280, kModeWinStatsTick = 180;
constexpr int32_t kLevelCue = 190, kLevelHookTick = 90, kWinCue = 90;
constexpr int32_t kFadeTick = 100, kHoldFadeTick = 40, kMarkerEnd = 100;
constexpr int32_t kHeldFade = 30000;

// Sound effects.
constexpr uint32_t kCueJingle = 96, kKindTwoJingle = 90, kStatsJingle = 93, kSkipSound = 289;

// Phases.
constexpr uint32_t kPhaseLevelSettingA = 9, kPhaseWin = 15, kPhaseLastRound = 13, kPhaseNextGame = 16;
constexpr uint32_t kPhaseNextSession = 17;

uint32_t match_state(ContextPointer context) {
    return load<uint32_t>(context.address + controller_fields::kMatchState);
}
uint32_t match_record(ContextPointer context) {
    return load<uint32_t>(context.address + controller_fields::kMatchRecord);
}
int16_t match_mode(ContextPointer context) { return load<int16_t>(match_state(context) + kStateMode); }
int32_t step_timer(ContextPointer context) { return load<int32_t>(match_state(context) + kStateTimer); }
void set_step_timer(ContextPointer context, int32_t ticks) {
    store<int32_t>(match_state(context) + kStateTimer, ticks);
}

uint32_t slot(uint32_t record, uint32_t index) { return record + kRecordSlots + kSlotSize * index; }
int8_t goals(uint32_t record, uint32_t side) { return load<int8_t>(slot(record, side) + kSlotGoals); }
int8_t team(uint32_t record, uint32_t side) { return load<int8_t>(slot(record, side) + kSlotTeam); }
bool controlled(uint32_t record, uint32_t side) { return load<int8_t>(slot(record, side) + kSlotControlled) != 0; }
bool scores_level(ContextPointer context) {
    const uint32_t record = match_record(context);
    return goals(record, 0) == goals(record, 1);
}

uint32_t as_argument(int32_t value) { return static_cast<uint32_t>(value); }

void play_jingle(uint32_t effect) { call_game(kPlaySoundB, effect); }

// The jingle of a decided match: the second one for record kind 2.
void play_win_jingle(ContextPointer context) {
    play_jingle(load<uint8_t>(match_record(context) + kRecordKind) == 2 ? kKindTwoJingle : kCueJingle);
}

// The team statistics panel of the bytes at 0C2E674C..0C2E674E at (x, y).
void draw_team_stats(uint32_t x, uint32_t y) {
    PushedWords position{y, x};
    call_game(kTeamStatsPanel, load<uint8_t>(kStatsRow), load<uint8_t>(kStatsFirst), load<uint8_t>(kStatsSecond), 0);
}

// Clears flag 0 of the sprite layers 0, 1, 2, 3 and 5.
void clear_result_layers() {
    for (const uint32_t layer : {0u, 1u, 2u, 3u, 5u}) call_game(kClearLayerFlag0, layer);
}

void show_statistics_and_options() {
    constexpr uint32_t kX = 38, kY = 18;
    clear_result_layers();
    draw_team_stats(kX, kY);
    call_game(kOptionsPanel);
}

// The jingles and panels of the countdown's fixed ticks.
void announce_at_tick(ContextPointer context) {
    if (scores_level(context)) {
        if (static_cast<uint8_t>(call_game<uint32_t>(kModeSettingA)) == 0) {
            if (match_mode(context) != 0) {
                if (step_timer(context) == kModeLevelCue) return play_jingle(kCueJingle);
                if (step_timer(context) != kModeStatsTick) return;
                show_statistics_and_options();
            } else {
                if (step_timer(context) == kLevelCue) return play_jingle(kCueJingle);
                if (step_timer(context) != kLevelHookTick) return call_game(kStripHook);
                call_game(kLevelTickHook);
            }
            return play_jingle(kStatsJingle);
        }
        if (match_mode(context) != 0) {
            if (step_timer(context) == kModeLevelCue) return play_jingle(kCueJingle);
            if (step_timer(context) == kModeStatsTick) show_statistics_and_options();
            return;
        }
        if (step_timer(context) == kLevelCue) play_jingle(kCueJingle);
        return;
    }
    if (match_mode(context) != 0) {
        if (step_timer(context) == kModeStatsTick) play_win_jingle(context);
        if (step_timer(context) == kModeWinStatsTick) show_statistics_and_options();
        return;
    }
    if (step_timer(context) == kWinCue) play_win_jingle(context);
}

// The result banner while a decided match of record kind 2 counts down, and the centred box cleared at tick 100
// outside the match modes.
void update_banners(ContextPointer context) {
    const uint32_t record = match_record(context);
    if (goals(record, 0) != goals(record, 1) && load<uint8_t>(record + kRecordKind) == 2) {
        const int32_t lastTick = match_mode(context) != 0 ? kModeStatsTick : kWinCue;
        if (step_timer(context) > lastTick) call_game(kShowResultBanner);
    }
    if (match_mode(context) == 0 && step_timer(context) == kFadeTick) call_game(kClearCentredBox);
}

// A button that ends the countdown early: pad 0 for the side the first pad plays (state +84 picks it), pad 1 for the
// other side, each only while a player controls that side; pad 2 only when no player controls either side.
// The side selection is read again after the first pad's test.
bool skip_pressed(ContextPointer context) {
    const auto first_pad_side = [&] { return load<uint32_t>(match_state(context) + kStateSwapSides); };
    if (controlled(match_record(context), first_pad_side()) && call_game<uint32_t>(kButtonFree, 0) != 0) return true;
    if (controlled(match_record(context), first_pad_side() ^ 1) && call_game<uint32_t>(kButtonFree, 1) != 0) {
        return true;
    }
    const uint32_t record = match_record(context);
    if (controlled(record, 0)) return false;
    if (controlled(record, 1)) return false;
    return call_game<uint32_t>(kButtonFree, 2) != 0;
}

// Outside the match modes the timer just runs out. In a match mode it stops at 1 until a button is pressed: the
// screen fade starts at tick 100 and is held at tick 40, and below tick 100 the option marker pulses.
void count_down(ContextPointer context) {
    if (match_mode(context) == 0) {
        if (step_timer(context) > 0) set_step_timer(context, step_timer(context) - 1);
        return;
    }
    if (step_timer(context) > 1) set_step_timer(context, step_timer(context) - 1);
    if (step_timer(context) == kFadeTick) {
        call_game(kScreenFadeReset);
        call_game(kScreenFadeStart, 2, 100);
    }
    if (step_timer(context) == kHoldFadeTick) store<uint32_t>(kFadeDelay, kHeldFade);
    const int32_t ticks = step_timer(context);
    if (ticks >= kMarkerEnd || ticks <= 0) return;
    call_game(kOptionMarker);
    if (skip_pressed(context)) {
        set_step_timer(context, 0);
        call_game(kPlaySoundA, kSkipSound);
    }
}

// The match goes on without a winner of the session (a level game, or a win in the wrong place): in a match mode
// to phase 27, or - when that does not apply - closing the current side's session; outside them to the last-round
// phase after round 4, else to the next game with the statistics panel at (62, 10).
void move_on_undecided(ContextPointer context) {
    if (match_mode(context) != 0) {
        if (call_game<uint32_t>(kEnterPhase27IfMode) != 0) return;
        call_game(kCloseSideSession, as_argument(load<int8_t>(match_record(context) + kRecordCurrentSide)));
        call_game(kSetPhase, kPhaseNextSession);
        return;
    }
    if (load<uint8_t>(match_record(context) + kRecordRound) == 4) {
        call_game(kCloseSideGame, 1);
        set_step_timer(context, 16);
        call_game(kSetPhase, kPhaseLastRound);
        return;
    }
    constexpr uint32_t kX = 62, kY = 10;
    call_game(kSetPhase, kPhaseNextGame);
    draw_team_stats(kX, kY);
}

// A level score: the label (frame 19377) centred in an 80 x 60 grid (unit not established) leaves layer 0, the
// record is marked level, and the game is counted as a draw - or, with the mode's setting A, the match goes to
// phase 9 with a 30-tick timer.
void settle_level(ContextPointer context, uint8_t eachGoals) {
    constexpr uint32_t kLabelFrame = 19377, kCellsWide = 80, kCellsHigh = 60;
    const int32_t width = load<uint8_t>(kLevelLabelSize + 4);
    const int32_t height = load<uint8_t>(kLevelLabelSize + 5);
    const int32_t x = (static_cast<int32_t>(kCellsWide) - width) / 2;
    const int32_t y = (static_cast<int32_t>(kCellsHigh) - height) / 2;
    call_game(kSpriteFreeAt, 0, as_argument(x), as_argument(y), kLabelFrame);
    store<uint8_t>(match_record(context) + kRecordLevelFlag, 1);
    if (static_cast<uint8_t>(call_game<uint32_t>(kModeSettingA)) != 0) {
        call_game(kSetPhase, kPhaseLevelSettingA);
        set_step_timer(context, 30);
        return;
    }
    constexpr int16_t kModeFive = 5;
    if (match_mode(context) == kModeFive) {
        call_game(kEnterPhase27IfMode);
    } else {
        const uint32_t record = match_record(context);
        call_game(kCountLevelGame, as_argument(team(record, 0)), as_argument(team(record, 1)));
    }
    if (load<uint8_t>(match_record(context) + kRecordMode) != 1) return move_on_undecided(context);
    if (eachGoals == 0) {
        const uint32_t record = match_record(context);
        const uint32_t current = static_cast<uint32_t>(load<int8_t>(record + kRecordCurrentSide));
        if (load<int8_t>(slot(record, current) + kSlotByte6) == 0) {
            store<int32_t>(match_state(context) + kStateWord80, 6);
        }
    }
    if (call_game<uint32_t>(kEnterPhase27IfMode) != 0) return;
    call_game(kLevelSessionStep);
    call_game(kSetPhase, kPhaseNextSession);
}

// The match is won and the winner is decided: phase 15 with a 65-tick timer and state 13 for the controller's
// +0x1C record.
void enter_win_phase(ContextPointer context) {
    call_game(kSetPhase, kPhaseWin);
    set_step_timer(context, 65);
    call_game(kPlayerSetState, load<uint32_t>(context.address + controller_fields::kMotionRecord), 13);
}

// A win: the statistics count it for the winner's team. In record mode 1 the side session closes with the result;
// otherwise a win of a side a player controls goes into the competition bracket, the rest moves on undecided.
void settle_win(ContextPointer context, uint8_t firstGoals, uint8_t secondGoals) {
    const bool firstWins = firstGoals >= secondGoals;
    {
        const uint32_t record = match_record(context);
        const uint32_t winner = firstWins ? 0 : 1;
        call_game(kCountWin, as_argument(team(record, winner)), as_argument(team(record, 1 - winner)));
    }
    if (load<uint8_t>(match_record(context) + kRecordMode) == 1) {
        call_game(kCloseSideSession, firstWins ? 1u : 0u);
        return enter_win_phase(context);
    }
    const uint32_t record = match_record(context);
    const bool controlledWin =
        (controlled(record, 0) && firstGoals > secondGoals) || (controlled(record, 1) && firstGoals < secondGoals);
    if (!controlledWin) return move_on_undecided(context);
    call_game(kStoreBracketEntry, load<uint32_t>(kCompetitionPointer));
    call_game(kCloseSideGame, 0);
    enter_win_phase(context);
}

// The timer ran out: the competition record of the match mode gets the score (in the first pad's order), and the
// result is settled.
void settle_result(ContextPointer context) {
    const uint32_t record = match_record(context);
    int32_t first = goals(record, 0), second = goals(record, 1);
    call_game(kResetMatchVars, 0);
    if (match_mode(context) != 0) clear_result_layers();
    call_game(kClearCornerBox);
    // The swap is undone only if the side selection is still 1 after the store (it is read again).
    if (load<int32_t>(match_state(context) + kStateSwapSides) == 1) std::swap(first, second);
    switch (match_mode(context)) {
        case 3:
            call_game(kStoreSessionResult, load<uint32_t>(kSessionRecordPointer), as_argument(first),
                      as_argument(second));
            break;
        case 1:
            call_game(kStoreGroupResult, load<uint32_t>(kGroupRecordPointer), as_argument(first), as_argument(second));
            break;
        case 2:
        case 12:
            call_game(kStoreKnockoutResult, load<uint32_t>(kKnockoutRecordPointer), as_argument(first),
                      as_argument(second));
            break;
        default: break;
    }
    if (load<int32_t>(match_state(context) + kStateSwapSides) == 1) std::swap(first, second);
    call_game(kSetStateBytes, 2, 0, 0, 0);
    const uint8_t firstGoals = static_cast<uint8_t>(first), secondGoals = static_cast<uint8_t>(second);
    if (firstGoals == secondGoals)
        settle_level(context, firstGoals);
    else
        settle_win(context, firstGoals, secondGoals);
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

// match_time_up_countdown: one frame of the countdown after the time is up (see the top of the file). Ends with a
// tail call of hud_panel_clear_slots.
void time_up_countdown(ContextPointer context) {
    {
        GuestFrame frame(64);   // r8..r13, pr and 36 bytes of locals
        announce_at_tick(context);
        update_banners(context);
        count_down(context);
        if (step_timer(context) == 0) {
            settle_result(context);
            keep_deciding_scorer(context);
        }
    }
    tail_call_game(kPanelClearSlots, load<uint32_t>(kPanelValue));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C5BC0, match_time_up_countdown, game::match::time_up_countdown)
