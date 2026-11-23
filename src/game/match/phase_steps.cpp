// Three short sequences of the match phase handlers (the tables at 0C13A0B8,
// 0C13A0C0 and 0C13A0C8, indexed by the step at +0x14 of the match state;
// match_calls.cpp runs them).
//
// Each sequence starts with a step that resets the match state, refreshes
// both sides, sets the step timer (+0x20) to 360 frames and goes straight on
// to the next step. That step waits for the active player's current event
// to be of one type (18, 12 or 10), reacting once when it is, shows the
// minute marker and the score text, and when the timer runs out loads an
// action slot into the active player's team record. What the event types
// stand for is not established; the names stay neutral.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kStepTimer = 0x20;              // match state: s32 frames left in the step
constexpr uint32_t kStep = 0x14;                   // match state: s16 step index
constexpr uint32_t kMode = 0x04;                   // match state: s16 mode (3: the main match mode)
constexpr uint32_t kStage = 0x12;                  // match state: s16
constexpr int16_t kMainMode = 3;
constexpr int16_t kStageWithInfo = 11;
constexpr int32_t kStepFrames = 360;

constexpr uint32_t kSetStateBytes = 0x0C0C85FA;    // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kUpdatePanel = 0x0C09AACE;      // hud_update_panel(value)
constexpr uint32_t kPanelValue = 0x0C2E4974;
constexpr uint32_t kResetState = 0x0C0C816E;       // match_setup_restart()
constexpr uint32_t kSetPlayerStates = 0x0C0926FE;  // match_set_all_players_state()
constexpr uint32_t kMatchInfo = 0x0C0E928C;        // hud_draw_match_info()
constexpr uint32_t kPenaltyList = 0x0C0EADFA;      // hud_draw_side_count()
constexpr uint32_t kMatchEvent = 0x0C0E99A6;       // hud_show_time_banner()
constexpr uint32_t kTeamStatInc3 = 0x0C0E88D6;     // team_stat_inc_03(side)
constexpr uint32_t kTeamStatInc4 = 0x0C0E88FE;     // team_stat_inc_04(side)
constexpr uint32_t kTeamDispatch = 0x0C104F60;     // team_dispatch_by_mode(team, value)
constexpr uint32_t kPlayerDispatch = 0x0C102C08;   // player_dispatch_by_mode(player, value)

constexpr uint32_t kMinuteMarker = 0x0C0EA90C;     // hud_draw_minute_marker(side, frames)
constexpr uint32_t kSetPhase = 0x0C0BD8FA;         // match_set_play_phase(phase)
constexpr uint32_t kSetFlagsPair = 0x0C078BA8;     // player_set_flags_pair(record, byte, value): +0x5C and +0x64
constexpr uint32_t kPlayerCard = 0x0C0EAA64;       // hud_clear_player_card()
constexpr uint32_t kCrowdReaction = 0x0C094618;        // match_goal_crowd_reaction(side)
constexpr uint32_t kRefreshSlots = 0x0C0E7654;     // player_refresh_slot_table(record, slot)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;        // rand_float_abs()
constexpr uint32_t kFocusCode = 0x0C2E209C;        // u32 written when the event arrives

constexpr int32_t kCrowdReactionFrame = 120;
constexpr int32_t kNextPhase = 2;
constexpr uint8_t kSlotLoaded = 2;                 // u8 written to +23 of the team record

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

// The side record (context +0x18): its +0 points to the side's data, +8 is
// the side byte.
uint32_t side_record(ContextPointer context) { return load<uint32_t>(context.address + 0x18); }
uint32_t side_data(ContextPointer context) { return load<uint32_t>(side_record(context)); }

constexpr uint32_t kActivePlayer = 792;            // side data: u32 index of the active player
constexpr uint32_t kQuiet = 120;                   // side data: u32, non-zero suppresses the HUD calls

uint32_t active_player(ContextPointer context, uint32_t sideData) {
    return MatchContext(context).player(load<uint32_t>(sideData + kActivePlayer));
}

// Which parts of the common start a sequence's first step runs.
struct StartSteps {
    bool matchInfo;          // the info panels at stage 11
    bool playerStates;       // match_set_all_players_state
    uint32_t teamStat;       // team_stat_inc_* for the side byte, or 0
    bool dispatch;           // team_dispatch_by_mode and player_dispatch_by_mode
};

// Steps the phase and runs the handler of the new step (a tail call).
void next_step(ContextPointer context, uint32_t table) {
    const uint32_t step = match_state(context) + kStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    const int32_t index = load<int16_t>(match_state(context) + kStep);
    tail_call_game(load<uint32_t>(table + 4 * static_cast<uint32_t>(index)));
}

// The step that starts a sequence: the match state is reset (and, depending
// on the sequence, the info panels shown, the players' states set, a side
// statistic counted and both sides given their mode refresh), the step timer
// is set to 360 and the next step of the table runs at once.
void start_sequence(ContextPointer context, uint32_t table, const StartSteps& steps) {
    constexpr uint32_t kModeRecord = 0x08;         // context: record whose +28 / +36 words go to the dispatchers
    constexpr uint32_t kTeam = 44, kPlayer = 48;   // context: the records the dispatchers work on
    {
        GuestFrame frame(4);    // pr
        call_game(kSetStateBytes, 1, 1, 1, 1);
        if (steps.matchInfo && load<int16_t>(match_state(context) + kStage) == kStageWithInfo) {
            call_game(kMatchInfo);
            call_game(kPenaltyList);
            call_game(kMatchEvent);
        }
        if (load<int16_t>(match_state(context) + kMode) == kMainMode) {
            call_game(kUpdatePanel, load<uint32_t>(kPanelValue));
        }
        call_game(kResetState);
        if (steps.playerStates) call_game(kSetPlayerStates);
        if (steps.teamStat != 0) {
            call_game(steps.teamStat, static_cast<uint32_t>(load<uint8_t>(side_record(context) + 8)));
        }
        if (steps.dispatch) {
            call_game(kTeamDispatch, load<uint32_t>(context.address + kTeam),
                      load<uint32_t>(load<uint32_t>(context.address + kModeRecord) + 28));
            call_game(kPlayerDispatch, load<uint32_t>(context.address + kPlayer),
                      load<uint32_t>(load<uint32_t>(context.address + kModeRecord) + 36));
        }
        store<int32_t>(match_state(context) + kStepTimer, kStepFrames);
    }
    next_step(context, table);
}

// The active player's current event: the s16 at +68 of the player indexes the
// table of event records at context +0x38. Its byte +16 is the event type,
// +17 a subtype.
uint32_t current_event(ContextPointer context, uint32_t player) {
    const int32_t code = load<int16_t>(player + 68);
    return load<uint32_t>(load<uint32_t>(context.address + 0x38) + 4 * static_cast<uint32_t>(code));
}

void draw_minute_marker(ContextPointer context, uint32_t sideData) {
    if (load<uint32_t>(sideData + kQuiet) != 0) return;
    const int32_t side = load<int8_t>(side_record(context) + 8);
    call_game(kMinuteMarker, side, load<int32_t>(match_state(context) + kStepTimer));
}

void draw_player_card(uint32_t sideData) {
    if (load<uint32_t>(sideData + kQuiet) == 0) call_game(kPlayerCard);
}

// The common tail of the waiting steps: the score text at 120 frames left,
// then the countdown. Returns the active player's team record once the timer
// has run out (after marking it), 0 while it is still running.
uint32_t count_down(ContextPointer context, uint32_t sideData, uint32_t player) {
    constexpr uint32_t kPlayerCode = 14;           // s8 of the player record
    if (load<int32_t>(match_state(context) + kStepTimer) == kCrowdReactionFrame) {
        call_game(kCrowdReaction, static_cast<int32_t>(load<int8_t>(player + kPlayerCode)));
    }
    const uint32_t timer = match_state(context) + kStepTimer;
    const int32_t left = load<int32_t>(timer);
    store<int32_t>(timer, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left > 0) return 0;
    const uint32_t team = load<uint32_t>(active_player(context, sideData) + 0xD00);
    store<uint8_t>(team + 23, kSlotLoaded);
    return team;
}

// Context +0x1C: a player-like record whose u8 state at +176 is the byte
// player_set_state writes.
constexpr uint32_t kFocusRecord = 0x1C;
constexpr uint32_t kFocusState = 176;

uint32_t focus_record(ContextPointer context) { return load<uint32_t>(context.address + kFocusRecord); }
uint8_t focus_state(ContextPointer context) { return load<uint8_t>(focus_record(context) + kFocusState); }

}  // namespace

// match_sequence_a_start, match_sequence_b_start, match_sequence_c_start, match_sequence_d_start: first steps of
// sequences. The later ones also show the match info panels at stage 11 and
// set every player's state; the third and fourth count a statistic for the
// side (statistic 3 and 4); the fourth skips the mode refresh.
void sequence_a_start(ContextPointer context) { start_sequence(context, 0x0C13A0B8, {false, false, 0, true}); }
void sequence_b_start(ContextPointer context) { start_sequence(context, 0x0C13A0C0, {true, true, 0, true}); }
void sequence_c_start(ContextPointer context) {
    start_sequence(context, 0x0C13A0C8, {true, true, kTeamStatInc3, true});
}
void sequence_d_start(ContextPointer context) {
    start_sequence(context, 0x0C13A0D8, {true, false, kTeamStatInc4, false});
}

// match_sequence_e_start: first step of the sequence at 0C13A0D0. The side (word +120
// of the context's +8 record) gets its counter at +956 of its team record
// and the player at +124 its counter at +260 of the player's team record
// incremented, the side's score part is added and its score text updated,
// and the step timer is taken from the record's +132 before the next step.
void sequence_e_start(ContextPointer context) {
    constexpr uint32_t kSetPlayerState = 0x0C076ED4;   // player_set_state(player, state)
    constexpr uint32_t kAddScorePart = 0x0C0945D6;     // match_add_score_part(side)
    constexpr uint32_t kModeRecord = 0x08;
    constexpr uint32_t kSide = 120, kPlayerIndex = 124, kTimer = 132;    // words of the mode record
    constexpr uint32_t kStateWord60 = 60;
    constexpr uint32_t kSideCounter = 956, kPlayerCounter = 260;
    constexpr uint8_t kPlayerState = 9;
    {
        GuestFrame frame(8);    // r13 and pr
        const uint32_t side = load<uint32_t>(load<uint32_t>(context.address + kModeRecord) + kSide);
        call_game(kSetStateBytes, 1, 1, 1, 1);
        call_game(kSetPlayerState, focus_record(context), kPlayerState);
        store<uint32_t>(match_state(context) + kStateWord60, 0);
        const uint32_t team = MatchContext(context).team(static_cast<uint8_t>(side));
        store<int8_t>(team + kSideCounter, static_cast<int8_t>(load<int8_t>(team + kSideCounter) + 1));
        const uint32_t playerIndex = load<uint32_t>(load<uint32_t>(context.address + kModeRecord) + kPlayerIndex);
        const uint32_t playerTeam = load<uint32_t>(MatchContext(context).player(playerIndex) + 0xD00);
        store<int16_t>(playerTeam + kPlayerCounter,
                       static_cast<int16_t>(load<int16_t>(playerTeam + kPlayerCounter) + 1));
        call_game(kAddScorePart, side);
        call_game(kCrowdReaction, side);
        store<uint32_t>(match_state(context) + kStepTimer,
                        load<uint32_t>(load<uint32_t>(context.address + kModeRecord) + kTimer));
    }
    next_step(context, 0x0C13A0D0);
}

// match_phase_start: first step of the phase at 0C13A0B0. Unless the flag at
// +173 of the context's +0x24 record is set it clears the byte at +172 and
// formats the number at +168 into the record; then the match state's +40 is
// cleared, the step advanced and the new step's handler run (a call, not a
// tail call here), ending in 0C0E0620.
void phase_start(ContextPointer context) {
    constexpr uint32_t kFormatNumber = 0x0C09311C;     // hud_display_apply_clock(record, value)
    constexpr uint32_t kAfterStep = 0x0C0E0620;
    constexpr uint32_t kTable = 0x0C13A0B0;
    constexpr uint32_t kNumberRecord = 0x24, kFlag = 173, kByte = 172, kNumber = 168;
    constexpr uint32_t kStateWord40 = 40;
    {
        GuestFrame frame(8);    // pr and the record
        if (load<int8_t>(load<uint32_t>(context.address + kNumberRecord) + kFlag) == 0) {
            store<int8_t>(load<uint32_t>(context.address + kNumberRecord) + kByte, 0);
            const uint32_t record = load<uint32_t>(context.address + kNumberRecord);
            call_game(kFormatNumber, record, load<uint32_t>(record + kNumber));
        }
        call_game(kSetStateBytes, 1, 1, 1, 1);
        store<uint32_t>(match_state(context) + kStateWord40, 0);
        const uint32_t step = match_state(context) + kStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t index = load<int16_t>(match_state(context) + kStep);
        call_game(load<uint32_t>(kTable + 4 * static_cast<uint32_t>(index)));
    }
    tail_call_game(kAfterStep);
}

// match_sequence_a_wait: waits for an event of type 18. When it comes the phase
// becomes 2, the focus record (context +0x1C) in state 4 gets the flag pair
// (1, 50) and the player card is shown.
// The timer's end loads action slot 1.
void sequence_a_wait(ContextPointer context) {
    constexpr uint8_t kEventType = 18, kFocusStateA = 4;
    constexpr uint32_t kActionSlot = 1;
    uint32_t team;
    {
        GuestFrame frame(16);    // r13, r12, pr and the event
        const uint32_t sideData = side_data(context);
        const uint32_t player = active_player(context, sideData);
        const uint32_t event = current_event(context, player);
        draw_minute_marker(context, sideData);
        if (load<uint8_t>(event + 16) == kEventType) {
            call_game(kSetPhase, kNextPhase);
            if (focus_state(context) == kFocusStateA) call_game(kSetFlagsPair, focus_record(context), 1, 50);
            draw_player_card(sideData);
        }
        team = count_down(context, sideData, player);
        if (team == 0) return;
    }
    tail_call_game(kRefreshSlots, team, kActionSlot);
}

// match_sequence_b_wait: waits for an event of type 12. When it comes the word at
// 0C2E209C becomes 4, the phase 2, the focus record gets (1, 80) for subtype 44 and
// (1, 40) otherwise, and the player card is shown. The timer's end loads
// action slot 4.
void sequence_b_wait(ContextPointer context) {
    constexpr uint8_t kEventType = 12, kLongSubtype = 44;
    constexpr uint32_t kFocus = 4, kActionSlot = 4;
    uint32_t team;
    {
        GuestFrame frame(16);    // r13, r12, r11 and pr
        const uint32_t sideData = side_data(context);
        const uint32_t player = active_player(context, sideData);
        const uint32_t event = current_event(context, player);
        draw_minute_marker(context, sideData);
        if (load<uint8_t>(event + 16) == kEventType) {
            store<uint32_t>(kFocusCode, kFocus);
            call_game(kSetPhase, kNextPhase);
            const int32_t hold = load<uint8_t>(event + 17) == kLongSubtype ? 80 : 40;
            call_game(kSetFlagsPair, focus_record(context), 1, hold);
            draw_player_card(sideData);
        }
        team = count_down(context, sideData, player);
        if (team == 0) return;
    }
    tail_call_game(kRefreshSlots, team, kActionSlot);
}

// match_sequence_c_wait: waits for an event of type 10. When it comes the phase
// becomes 2 and the word at 0C2E209C 5, a focus record in state 6 gets (1, 20) for
// subtype 38 and (1, 40) otherwise, the player card is shown and, in the
// main mode, the flag pair at 0C2E6530 is set (the byte telling whether the
// float at +16 of the object at +14488 of the context's +4 record is
// positive). The timer's end loads a random action slot between 7 and 18.
void sequence_c_wait(ContextPointer context) {
    constexpr uint8_t kEventType = 10, kShortSubtype = 38, kFocusStateC = 6;
    constexpr uint32_t kFocus = 5;
    constexpr uint32_t kFlagWord = 0x0C2E6530, kFlagByte = 0x0C2E6532;    // u16 and u8
    constexpr uint32_t kObject = 14488, kObjectValue = 16;
    constexpr float kSlotSpread = 11.0f;
    constexpr int32_t kFirstSlot = 7, kLastSlot = 18;
    uint32_t team, slot;
    {
        GuestFrame frame(16);    // r13, r12, r11 and pr
        const uint32_t sideData = side_data(context);
        const uint32_t player = active_player(context, sideData);
        const uint32_t event = current_event(context, player);
        draw_minute_marker(context, sideData);
        if (load<uint8_t>(event + 16) == kEventType) {
            call_game(kSetPhase, kNextPhase);
            store<uint32_t>(kFocusCode, kFocus);
            if (focus_state(context) == kFocusStateC) {
                const int32_t hold = load<uint8_t>(event + 17) == kShortSubtype ? 20 : 40;
                call_game(kSetFlagsPair, focus_record(context), 1, hold);
            }
            draw_player_card(sideData);
            if (load<int16_t>(match_state(context) + kMode) == kMainMode) {
                store<uint16_t>(kFlagWord, 1);
                const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + 4) + kObject);
                store<uint8_t>(kFlagByte, load<float>(object + kObjectValue) > 0.0f ? 1 : 0);
            }
        }
        team = count_down(context, sideData, player);
        if (team == 0) return;
        // The random value is truncated and offset first; the range test then
        // looks at its low byte only and keeps the whole word when it passes.
        slot = op_ftrc(call_game<float>(kRandomAbs) * kSlotSpread) + kFirstSlot;
        const int32_t low = static_cast<uint8_t>(slot);
        if (low < kFirstSlot) {
            slot = kFirstSlot;
        } else if (low > kLastSlot) {
            slot = kLastSlot;
        }
    }
    tail_call_game(kRefreshSlots, team, slot);
}

// match_resume_check (0C13A0F4): counts the step timer down and waits until the
// replay playback step (replay_playback_step) or a pending flag (0C349F18) says so, or
// the ball-crossing test holds once the timer has gone negative. Then it
// picks the next phase: 14 or 20 (20 when play can be resumed at once, by
// match_call_action_code_1) in the normal case, 7 (and mode 2 of the context's +8
// record) when that record is in mode 3, 1 with a player reset at stage 10,
// otherwise 5, 4 or 1 by the state word +14748 of the context's +4 record.
// Every exit hides message 0x4C05's layers (0, 1, 5), issues sound cue 95
// and updates the HUD panel.
void resume_check(ContextPointer context) {
    constexpr uint32_t kPending = 0x0C349F18;          // s8
    constexpr uint32_t kFlag29ec69 = 0x0C29EC69;       // u8, cleared with the pending flag
    constexpr uint32_t kRestartFlag = 0x0C29E16E;      // s8
    constexpr uint32_t kFlag29e168 = 0x0C29E168;       // u8
    constexpr uint32_t kCueQuiet = 0x0C25B77C;         // u32
    constexpr uint32_t kReplayPlaybackStep = 0x0C0D0380;   // replay_playback_step(): non-zero when done
    constexpr uint32_t kBallCrossed = 0x0C0D1DA0;      // match_side_can_score()
    constexpr uint32_t kResumeNow = 0x0C0BF41C;        // match_call_action_code_1()
    constexpr uint32_t kResetPlayer = 0x0C077F18;      // player_init_motion_state(player)
    constexpr uint32_t kShowMessage = 0x0C0EADE2;      // hud_place_default_sprite()
    constexpr uint32_t kClearLayerFlag = 0x0C122C3C;   // sprite_layer_clear_flag0_all(layer)
    constexpr uint32_t kSoundCue = 0x0C115F88;         // snd_cue_cmd_12(cue)
    constexpr uint32_t kModeRecord = 0x08, kModeWord = 112;
    constexpr uint32_t kMatchRecord = 0x0C, kMatchKind = 9;
    constexpr uint32_t kStateWord84 = 84, kOutcome = 14748;
    constexpr int32_t kSpecialMode = 3;
    constexpr uint8_t kKindNormal = 2;
    constexpr int16_t kStagePlayerReset = 10;
    {
        GuestFrame frame(8);    // r13 and pr
        const uint32_t timer = match_state(context) + kStepTimer;
        store<int32_t>(timer, static_cast<int32_t>(load<uint32_t>(timer) - 1));
        if (load<int8_t>(kPending) == 0 && call_game<uint32_t>(kReplayPlaybackStep) == 0) {
            if (call_game<uint32_t>(kBallCrossed) == 0) return;
            if (load<int32_t>(match_state(context) + kStepTimer) >= 0) return;
        }
        store<uint8_t>(kPending, 0);
        store<uint8_t>(kFlag29ec69, 0);
        const auto mode = [&] { return load<int32_t>(load<uint32_t>(context.address + kModeRecord) + kModeWord); };
        if (mode() != kSpecialMode && load<int8_t>(kRestartFlag) == 0 &&
            load<uint8_t>(load<uint32_t>(context.address + kMatchRecord) + kMatchKind) == kKindNormal) {
            const bool resume = load<uint32_t>(match_state(context) + kStateWord84) == 0 &&
                                load<uint32_t>(kCueQuiet) == 0 && call_game<uint32_t>(kResumeNow) != 0;
            call_game(kSetPhase, resume ? 20 : 14);
            store<uint8_t>(kFlag29e168, 0);
        } else if (mode() == kSpecialMode) {
            store<uint32_t>(load<uint32_t>(context.address + kModeRecord) + kModeWord, 2);
            call_game(kSetPhase, 7);
        } else if (load<uint8_t>(kRestartFlag) != 1 &&
                   load<int16_t>(match_state(context) + kStage) == kStagePlayerReset) {
            call_game(kSetPhase, 1);
            call_game(kResetPlayer, focus_record(context));
        } else {
            store<uint8_t>(kRestartFlag, 0);
            const auto outcome = [&] { return load<int32_t>(load<uint32_t>(context.address + 4) + kOutcome); };
            if (outcome() == 3) {
                call_game(kSetPhase, 5);
            } else {
                call_game(kSetPhase, outcome() == 2 ? 4 : 1);
            }
        }
        call_game(kShowMessage);
        call_game(kClearLayerFlag, 0);
        call_game(kClearLayerFlag, 1);
        call_game(kClearLayerFlag, 5);
        call_game(kSoundCue, 95);
    }
    tail_call_game(kUpdatePanel, load<uint32_t>(kPanelValue));
}

// match_set_phase: switches the match state's mode (+4; values of 13 and
// above become 0). The scene index (+6), the saved scene byte 0C25B764 and
// the word 0C25B770 are cleared, +8 too unless the new mode is 3 or 10;
// entering mode 7 releases sound channel 10 and clears +0x18. Then the
// position condition, the HUD layer offsets and the sprite layer flags are
// reset.
void set_mode(ContextPointer context, uint32_t mode) {
    constexpr uint32_t kModeCount = 13;
    constexpr uint32_t kScene = 6, kWord8 = 8, kFrames = 0x18;
    constexpr uint32_t kSavedScene = 0x0C25B764, kWord25b770 = 0x0C25B770;
    constexpr int16_t kKeepWord8A = 10, kKeepWord8B = 3, kReleaseMode = 7;
    constexpr uint32_t kReleaseChannel = 0x0C124834;   // snd_channel_release(channel)
    constexpr uint32_t kCheckPosition = 0x0C093D24;    // match_check_pos_cond()
    constexpr uint32_t kResetLayerOffsets = 0x0C0E8BA4;    // hud_reset_layer_offsets()
    constexpr uint32_t kClearLayerFlags = 0x0C0E8BD0;  // hud_clear_layer_flags()
    constexpr uint32_t kThunk122cc0 = 0x0C0E9070;      // sprite_layer_clear_flags_all_thunk()
    {
        GuestFrame frame(8);    // r13 and pr
        store<int16_t>(match_state(context) + kMode, static_cast<int16_t>(mode >= kModeCount ? 0 : mode));
        store<int16_t>(match_state(context) + kScene, 0);
        store<int8_t>(kSavedScene, 0);
        store<uint32_t>(kWord25b770, 0);
        const int16_t newMode = load<int16_t>(match_state(context) + kMode);
        if (newMode != kKeepWord8A && newMode != kKeepWord8B) store<int16_t>(match_state(context) + kWord8, 0);
        if (load<int16_t>(match_state(context) + kMode) == kReleaseMode) {
            call_game(kReleaseChannel, 10);
            store<uint32_t>(match_state(context) + kFrames, 0);
        }
        call_game(kCheckPosition);
        call_game(kResetLayerOffsets);
        call_game(kClearLayerFlags);
    }
    tail_call_game(kThunk122cc0);
}

// match_sequence_d_wait: the wait step of the sequence at 0C13A0D8. It waits for the active player's float at +1184 to
// pass a threshold that depends on the current event: above 14 for subtype 50, above 10 for subtype 49, above 18
// for event types 14 and 3. Then the word at 0C2E209C becomes 7, the phase 2, the focus record gets the flag pair
// (1, 120) for subtype 50 and (1, 48) otherwise, player_mark_side_slots marks the side's slots (0 for subtype 50, 2 for 49,
// 1 otherwise) and the player card and stat boxes are cleared. Its timer counts down while positive or while the
// word behind context +0x10 is set, and once it is out (or has gone below -59) the team record loads action slot
// 4 and the match state's +60 is cleared. The subtype is kept in a stack byte, as in the original; the event's
// subtype is re-read from the event after the phase change.
void sequence_d_wait(ContextPointer context) {
    constexpr uint8_t kSubtypeFar = 50, kSubtypeNear = 49, kTypeA = 14, kTypeB = 3;
    constexpr uint32_t kPlayerValue = 1184;        // player: float compared with the thresholds
    constexpr uint32_t kFocus = 7, kActionSlot = 4;
    constexpr uint32_t kMarkSlots = 0x0C0F2418;    // player_mark_side_slots(side record, mode)
    constexpr uint32_t kClearStatBoxes = 0x0C0EA7D4;  // hud_clear_stat_boxes()
    constexpr uint32_t kHoldWord = 0x10;           // context: u32 address of a word that keeps the timer running
    constexpr uint32_t kStateWord60 = 60;
    constexpr int32_t kOverrun = -60;
    GuestFrame frame(24);    // four saved registers, pr and the subtype byte
    const uint32_t sideData = side_data(context);
    const uint32_t player = active_player(context, sideData);
    const uint32_t event = current_event(context, player);
    store<int8_t>(frame[0], load<int8_t>(event + 17));
    const uint8_t type = load<uint8_t>(event + 16);
    draw_minute_marker(context, sideData);
    const uint8_t subtype = load<uint8_t>(frame[0]);
    const bool reached = (subtype == kSubtypeFar && load<float>(player + kPlayerValue) > 14.0f) ||
                         (subtype == kSubtypeNear && load<float>(player + kPlayerValue) > 10.0f) ||
                         ((type == kTypeA || type == kTypeB) && load<float>(player + kPlayerValue) > 18.0f);
    if (reached) {
        store<uint32_t>(kFocusCode, kFocus);
        call_game(kSetPhase, kNextPhase);
        if (load<uint8_t>(event + 17) == kSubtypeFar) {
            call_game(kSetFlagsPair, focus_record(context), 1, 120);
            call_game(kMarkSlots, side_record(context), 0);
        } else {
            call_game(kSetFlagsPair, focus_record(context), 1, 48);
            const int32_t mode = load<uint8_t>(event + 17) == kSubtypeNear ? 2 : 1;
            call_game(kMarkSlots, side_record(context), mode);
        }
        draw_player_card(sideData);
        call_game(kClearStatBoxes);
    }
    const uint32_t state = match_state(context);
    if (load<int32_t>(state + kStepTimer) > 0 || load<uint32_t>(load<uint32_t>(context.address + kHoldWord)) != 0) {
        const int32_t left = load<int32_t>(state + kStepTimer);
        store<int32_t>(state + kStepTimer, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
        if (left > kOverrun) return;
    }
    const uint32_t team = load<uint32_t>(active_player(context, sideData) + 0xD00);
    store<uint8_t>(team + 23, kSlotLoaded);
    call_game(kRefreshSlots, team, kActionSlot);
    store<uint32_t>(match_state(context) + kStateWord60, 0);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BFAC0, match_sequence_a_start, game::match::sequence_a_start)
VS2_GAME_FUNCTION(0x0C0BFC58, match_sequence_b_start, game::match::sequence_b_start)
VS2_GAME_FUNCTION(0x0C0BFDEA, match_sequence_c_start, game::match::sequence_c_start)
VS2_GAME_FUNCTION(0x0C0C071C, match_sequence_d_start, game::match::sequence_d_start)
VS2_GAME_FUNCTION(0x0C0C0026, match_sequence_e_start, game::match::sequence_e_start)
VS2_GAME_FUNCTION(0x0C0BF3C8, match_phase_start, game::match::phase_start)
VS2_GAME_FUNCTION(0x0C0BFB50, match_sequence_a_wait, game::match::sequence_a_wait)
VS2_GAME_FUNCTION(0x0C0BFCCC, match_sequence_b_wait, game::match::sequence_b_wait)
VS2_GAME_FUNCTION(0x0C0BFEB8, match_sequence_c_wait, game::match::sequence_c_wait)
VS2_GAME_FUNCTION(0x0C0C07A8, match_sequence_d_wait, game::match::sequence_d_wait)
VS2_GAME_FUNCTION(0x0C0C1244, match_resume_check, game::match::resume_check)
VS2_GAME_FUNCTION(0x0C0A4A48, match_set_phase, game::match::set_mode)
