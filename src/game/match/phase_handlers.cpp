// Steps of the match sequences. The handler table at 0C13A0A0..0C13A104 is read through windows (one per match
// mode, see match_calls.cpp): the dispatcher of a mode runs entry `step` of its window, the step being the s16 at
// +0x14 of the match state, and a step that finishes increments it and often runs the next entry of its window at
// once (a tail call). Their results are dead: the dispatchers and the routine that runs them (0C0BDA66) never read
// r0 after the call, so these are declared void unless returning the value costs nothing.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

// Match controller (the context pointer) and match state fields.
constexpr uint32_t kContextWorld = 0x04;             // context: u32 the world record (out_of_play.cpp)
constexpr uint32_t kContextPair = 0x08;              // context: u32 record of a pair of players (indices +124, +128)
constexpr uint32_t kContextMatchRecord = 0x0C;       // context: u32 the match record (match_record.h)
constexpr uint32_t kContextFocusRecord = 0x1C;       // context: u32 record of the replay/restart focus
constexpr uint32_t kContextDisplay = 0x24;           // context: u32 display record of hud_display_state_step
constexpr uint32_t kStateMode = 0x04;                // match state: s16 mode
constexpr uint32_t kStateStage = 0x12;               // match state: s16 stage
constexpr uint32_t kStateStep = 0x14;                // match state: s16 phase (index of the handler table)
constexpr uint32_t kStateTimer = 0x20;               // match state: s32 step timer
constexpr uint32_t kStateWord84 = 0x54;              // match state: s32, 1 selects the long whistle path
constexpr uint32_t kSideCounter = 0x0E;              // slot record: s8 per-side counter (SlotRecord::kCounter)
constexpr int16_t kMainMode = 3;
constexpr int16_t kStageWithInfo = 11;

constexpr uint32_t kFrameCounter = 0x0C29E19E;       // s16 frame counter of the phase
constexpr uint32_t kPlayerPointers = 0x0C2E42A8;     // 96 words: address of each player record
constexpr uint32_t kPlayerPointersEnd = kPlayerPointers + 384;
constexpr uint32_t kPlayerFlag = 1;                  // player record: u8 cleared when the counter reaches the limit
constexpr uint32_t kRequestWord = 0x0C25B770;        // u32 set to 1 to end the sequence (as in phase_steps.cpp)
constexpr uint32_t kRecordIndex = 0x0C29E15A;        // u8 index of the goal record being replayed
constexpr uint32_t kNetHitMask = 0x0C2DDFE0;         // u8: kind bits of the nets hit in a goal (goal_net.cpp)
constexpr uint32_t kGoalPoints = 0x0C2E4878;         // u32 goal-of-the-day points of the current goal
constexpr uint32_t kCountdown = 0x0C2E6530;          // u16 frame counter of the steering phase
// The window of the handler table that starts with match_restart_step.
constexpr uint32_t kRestartSteps = 0x0C13A0A8;

// Display record (context +0x24) fields.
constexpr uint32_t kDisplayValue = 168;              // u32 value formatted by sub_0c09311c
constexpr uint32_t kDisplayPending = 172;            // u8 cleared before the display is refreshed
constexpr uint32_t kDisplayShown = 173;              // s8, zero while the display still has to be refreshed

constexpr uint32_t kFormatNumber = 0x0C09311C;       // hud_display_apply_clock(display, value)
constexpr uint32_t kDisplayStep = 0x0C093C18;        // hud_display_state_step(display)
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E;  // hud_place_scaled_panels()
constexpr uint32_t kEffectTableRefresh = 0x0C090F50; // effect_table_refresh()
constexpr uint32_t kSoundCue12 = 0x0C115F88;         // snd_cue_cmd_12(value)
constexpr uint32_t kSoundCue8 = 0x0C115F4A;          // snd_cue_cmd_8()
constexpr uint32_t kPlaySound = 0x0C11603E;          // snd_play_se_a(id)
constexpr uint32_t kResetMatchState = 0x0C0C816E;    // match_setup_restart()
constexpr uint32_t kTeamClearRoundFlags = 0x0C0FF0E8;  // team_clear_round_flags(team)
constexpr uint32_t kPlayerStepState = 0x0C095D2E;    // ai_players_frame_step(players)
constexpr uint32_t kTeamFrameUpdate = 0x0C0FF0B8;    // match_frame_update_0c0ff0b8(team)
constexpr uint32_t kPlayerCheckPair = 0x0C0961E6;    // ai_pair_step_entry(players)
constexpr uint32_t kControlSwitchCheck = 0x0C0FF6E6; // team_follow_active_slot(team)
constexpr uint32_t kPairDistance = 0x0C096240;       // ai_pair_distance_to_record(players)
constexpr uint32_t kMatchInfoPanels = 0x0C0E928C;    // hud_draw_match_info()
constexpr uint32_t kSideCount = 0x0C0EADFA;        // hud_draw_side_count()
constexpr uint32_t kTeamScores = 0x0C0AD314;         // hud_draw_team_scores()
constexpr uint32_t kMatchEvent = 0x0C0E99A6;         // hud_show_time_banner()
constexpr uint32_t kSetAllPlayersState = 0x0C0926FE; // match_set_all_players_state()
constexpr uint32_t kClearBallState = 0x0C0B59CC;     // match_clear_ball_state()
constexpr uint32_t kSoundQueuesReset = 0x0C0765CA;   // snd_queues_reset()
constexpr uint32_t kSetSlotField36 = 0x0C0AD2F4;     // match_set_slot_field_36(side, value)
constexpr uint32_t kPlayerEligibleCheck = 0x0C0FDBD2;  // player_eligible_check(team)
constexpr uint32_t kPlaybackStep = 0x0C0D0380;      // replay_playback_step(): 1 when the playback ended
constexpr uint32_t kInitSlot = 0x0C0D2AB8;           // player_init_goal_replay_slot(record)
constexpr uint32_t kAddEvent = 0x0C0D0038;           // replay_start_goal_playback(restore, index, window)

// Fields of the pair record (context +0x08; ai_pair_distance_to_record keeps the pair's distance at +208).
constexpr uint32_t kPairPlayKind = 112;              // s32 kind of play: 3 and 2 select special paths
constexpr uint32_t kDecisionTeam = 120;              // s32 index of a team (context +0x4C table)
constexpr uint32_t kDecisionPlayer = 124;            // s32 index of the player concerned (context +0xC4 table)
constexpr uint32_t kDecisionFocus = 128;             // s32 index of the player the camera follows
constexpr uint32_t kDecisionFrame = 132;             // s32 frame the decision started
constexpr uint32_t kDecisionKind = 136;              // s8 1 or 2 (0: none)
constexpr uint32_t kDecisionLastTeam = 140;          // copies of the team, player and kind once handled
constexpr uint32_t kDecisionLastPlayer = 144;
constexpr uint32_t kDecisionLastKind = 148;
constexpr uint32_t kPlayerCode = 14;                 // player: s8 row of the per-team tables
constexpr uint32_t kPlayerSideRecord = 0xD00;        // player: u32 its team-side record
constexpr uint32_t kSideTotal = 14;                  // team-side record: s8 sum of the kinds received
constexpr uint32_t kSideOut = 15;                    // team-side record: u8 set once the sum reaches 2
constexpr uint32_t kTeamDecisions = 124;             // team record: s8 count of players whose sum reached 2
constexpr uint32_t kDecisionCounts = 0x0C2E65B4;     // 3 bytes per team code: +1 kind-1 count, +2 kind-2 count
constexpr uint32_t kEvent = 0x0C2E4720;              // u32 (match_state_checks.cpp)
constexpr uint32_t kEventTimer = 0x0C2E4724;         // u32
constexpr uint32_t kPreviousEvent = 0x0C2E472C;      // u32
constexpr uint32_t kSideRecordPoint = 36;            // side record (context +0x18): two floats, x then z
constexpr uint32_t kStateWord60 = 60;                // match state: s32

constexpr uint32_t kLookupPoseIndices = 0x0C0DFFE8;  // player_lookup_pose_indices(player)
constexpr uint32_t kZoneCheck = 0x0C0655C8;          // ai_role_overlap() -> u8
constexpr uint32_t kClampSteps = 0x0C0C00D4;         // match_decision_draw_sprites(kind, frames, flag)
constexpr uint32_t kSetPhase = 0x0C0BD8FA;           // match_set_phase_0c0bd8fa(phase)
constexpr uint32_t kClassifyPoint = 0x0C100564;      // player_classify_point(team, x, z) -> flag bit
constexpr uint32_t kCheckFlag = 0x0C0BEE80;          // match_late_lead_check()
constexpr uint32_t kStartStateClip = 0x0C0E0234;     // player_start_state_clip(player)

// Goal step (match_goal_step).
constexpr uint32_t kWorldGoalSide = 14752;           // world record: s32 goal side (0 or 1, -2 for none)
constexpr uint32_t kPairScorer = 176;                // pair record: s32 index of the scoring player (-2 for none)
constexpr uint32_t kSideCode = 12;                   // team-side record: s8 the side the player plays for
constexpr uint32_t kRecordMode = 8;                  // match record: u8 mode
constexpr uint32_t kRecordCurrentSide = 10;          // match record: s8 current side
constexpr uint32_t kTeamGoals = 957;                 // team record: s8 counter bumped for a goal
constexpr uint32_t kLastScorer = 0x0C2E4700;         // s32 scorer kept for the record
constexpr uint32_t kRestartFlag = 0x0C29E16E;        // s8 (goal_crossing.cpp)
constexpr uint32_t kGoalKindBits = 0x0C2E4734;       // u8 bits 0, 1, 2 choose the goal music
constexpr uint32_t kGoalRecords = 0x0C29E1A0;        // goal records, 120 bytes each
constexpr uint32_t kGoalRecordSize = 120;
constexpr uint32_t kGoalRecordSide = 10;             // goal record: halfword holding the side in bits 4..5
constexpr uint32_t kGoalSideField = 0x0402;          // bitfield: offset 4, width 2
constexpr uint32_t kGoalOfDayBest = 0x0C2E486C;      // s16 best goal-of-the-day points
constexpr uint32_t kPanelValue = 0x0C2E4974;         // u32 handed to the slot-rect and panel calls
constexpr uint32_t kSlotRecordGoals = 14;            // slot record: u8 counter (the side's goals)
// The window of the handler table that starts with match_goal_step.
constexpr uint32_t kGoalSteps = 0x0C13A0F0;

constexpr uint32_t kResetPlayers = 0x0C0B59EA;       // match_reset_player_side_blocks()
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kHideSlotRect = 0x0C09AF72;       // hud_hide_slot_rect(value, slot, flag)
constexpr uint32_t kPlacePanelSprites = 0x0C09AD32;  // hud_panel_place_sprites(value)
constexpr uint32_t kResultText = 0x0C0EAC5E;         // hud_draw_caption_bars()
constexpr uint32_t kGoalNetReset = 0x0C0CB07C;       // goal_net_reset()
constexpr uint32_t kSoundResetMain = 0x0C115F9A;     // snd_cmd_reset_main()
constexpr uint32_t kReplayDirect = 0x0C0CDC92;       // 0C0CDC92(): replay set-up when the pair's +112 is 3
constexpr uint32_t kReplayShort = 0x0C0CE3A8;        // 0C0CE3A8()
constexpr uint32_t kBuildGoalRecord = 0x0C0CE7A8;    // replay_build_goal_record()
constexpr uint32_t kEngineWordGet = 0x0C1230DA;      // engine_word_0c1aa854_get()
constexpr uint32_t kEngineWordSet = 0x0C1230E0;      // engine_word_0c1aa854_set(value)
constexpr uint32_t kActiveSideReady = 0x0C0AD388;    // match_active_side_ready() -> u8
constexpr uint32_t kLoadSound = 0x0C1246BC;          // snd_channel_load_sound(id, channel, bank)
constexpr uint32_t kPlayTrack = 0x0C115FE4;          // snd_play_track(track)
constexpr uint32_t kClearToScore = 0x0C0ACD7C;       // goal_is_clear_to_score() -> 0 / 1
constexpr uint32_t kShowGoalPoints = 0x0C0E8EAC;     // 0C0E8EAC(points, new best)
constexpr uint32_t kQueuePattern = 0x0C0766C0;       // snd_queue_push_pattern_7351(value, count)
constexpr uint32_t kQueueBytes = 0x0C076600;         // snd_queue_push_bytes(value, count, flag)
constexpr uint32_t kQueueStub = 0x0C0767F6;          // an empty routine (rts) called with three arguments

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

// Runs `step` on both team records (context +0x4C, +0x50), each loaded right before its call.
void for_each_team(ContextPointer context, uint32_t step) {
    for (uint32_t side = 0; side < 2; ++side) call_game(step, MatchContext(context).team(side));
}

}  // namespace

// match_restart_step @0C0BF05C: step 0 of the window at 0C13A0A8, the restart after a stoppage. Refreshes the number
// display if it is still pending, resets the match state and both teams (round flags, frame update, control switch) and
// the player pairs, shows the info panels in the main mode and plays the whistle: the short one (309) when both side
// counters are zero or word +0x54 is 1 outside the info stage; otherwise the long one (307) with cue 8 and the players'
// countdown state. Then it sets the step timer to 75 frames, clears the goal bookkeeping (net mask, points, two focus
// bytes, the steering countdown), resets the sound queues, hands both side counters to match_set_slot_field_36, checks
// every team's eligible players and runs the window's next step at once (a tail call). The two stack words mirror the
// original's locals.
void restart_step(ContextPointer context) {
    constexpr uint8_t kNoEffects = 0xFF;          // match record +35
    constexpr uint32_t kMatchRecordEffects = 35;
    constexpr uint32_t kFocusByteA = 204, kFocusByteB = 205;
    constexpr uint32_t kSoundCueLevel = 127;
    constexpr uint32_t kShortWhistle = 309, kLongWhistle = 307;
    constexpr int32_t kRestartFrames = 75;
    uint32_t next;
    {
        GuestFrame frame(28);    // four saved registers, pr and two locals
        const uint32_t display = context.address + kContextDisplay;
        if (load<int8_t>(load<uint32_t>(display) + kDisplayShown) == 0) {
            store<uint8_t>(load<uint32_t>(display) + kDisplayPending, 0);
            const uint32_t record = load<uint32_t>(display);
            store<uint32_t>(frame[4], record);
            const uint32_t value = load<uint32_t>(record + kDisplayValue);
            call_game(kFormatNumber, load<uint32_t>(frame[4]), value);
            call_game(kDisplayStep, load<uint32_t>(display));
        }
        call_game(kSetStateBytes, 1u, 1u, 1u, 0u);
        call_game(kPlaceScaledPanels);
        if (load<uint8_t>(load<uint32_t>(context.address + kContextMatchRecord) + kMatchRecordEffects) == kNoEffects) {
            call_game(kEffectTableRefresh);
        }
        call_game(kSoundCue12, kSoundCueLevel);
        call_game(kResetMatchState);
        for_each_team(context, kTeamClearRoundFlags);
        call_game(kPlayerStepState, load<uint32_t>(context.address + kContextPair));
        for_each_team(context, kTeamFrameUpdate);
        call_game(kPlayerCheckPair, load<uint32_t>(context.address + kContextPair));
        for_each_team(context, kControlSwitchCheck);
        call_game(kPairDistance, load<uint32_t>(context.address + kContextPair));

        if (load<int16_t>(match_state(context) + kStateMode) == kMainMode) {
            call_game(kMatchInfoPanels);
            call_game(kSideCount);
            call_game(kTeamScores);
            call_game(kMatchEvent);
            const MatchRecord record(context);
            store<uint32_t>(frame[0], record.address());
            const uint32_t first = load<uint8_t>(record.slot_at(0) + kSideCounter);
            const uint32_t second = load<uint8_t>(record.slot_at(1) + kSideCounter);
            const bool shortWhistle = first + second == 0 ||
                                      (load<int32_t>(match_state(context) + kStateWord84) == 1 &&
                                       load<int16_t>(match_state(context) + kStateStage) != kStageWithInfo);
            if (shortWhistle) {
                call_game(kPlaySound, kShortWhistle);
            } else {
                call_game(kSoundCue8);
                call_game(kPlaySound, kLongWhistle);
                call_game(kSetAllPlayersState);
            }
        }
        store<int32_t>(match_state(context) + kStateTimer, kRestartFrames);
        call_game(kClearBallState);
        store<uint8_t>(kNetHitMask, 0);
        store<uint32_t>(kGoalPoints, 0);
        store<uint8_t>(load<uint32_t>(context.address + kContextFocusRecord) + kFocusByteA, 0);
        store<uint16_t>(kCountdown, 0);
        store<uint8_t>(load<uint32_t>(context.address + kContextFocusRecord) + kFocusByteB, 0);
        call_game(kSoundQueuesReset);
        for (uint32_t side = 0; side < 2; ++side) {
            const int32_t counter = load<int8_t>(MatchRecord(context).slot_at(side) + kSideCounter);
            call_game(kSetSlotField36, side, counter);
        }
        for_each_team(context, kPlayerEligibleCheck);

        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t index = load<int16_t>(match_state(context) + kStateStep);
        next = load<uint32_t>(kRestartSteps + 4 * static_cast<uint32_t>(index));
    }
    tail_call_game(next);
}

// match_pair_decision_step @0C0C0432: step 1 of the window at 0C13A0D0, a decision about a player (kind 1 or 2 at +136
// of the pair record). The bookkeeping looks like card accounting - a player whose kinds add up to 2 is marked at +15
// of his team-side record and counted in his team - but that reading is not established, so the names stay neutral.
// Each frame the followed player's pose indices are refreshed and sub_0c0c00d4 gets the kind, the frames since the
// decision and whether the player's sum would reach 2. The step ends when its timer was already 0, or when sub_0c0655c8
// reports and more than 40 frames have passed: the kind is counted per team code, the match state's +60 set while the
// decision is younger than 60 frames, and the next phase chosen - 11 directly, or 8 / 7 by where the side record's
// point lies (player_classify_point bits 2 and 3), switching to 19 when the event timer is at 30. Then the followed
// player's clip restarts, the decision is copied to +140..+148 and, for a kind, added to the player's sum.
void decision_step(ContextPointer context) {
    constexpr int32_t kOutSum = 2;
    constexpr int32_t kMinFrames = 40, kRecentFrames = 60;
    constexpr int16_t kModeDirect = 1;
    constexpr int32_t kSideDirect = 3;
    constexpr uint32_t kPhaseDirect = 11, kPhaseInside = 8, kPhaseOutside = 7, kPhaseEvent = 19;
    constexpr uint32_t kClassifyMask = 0xC;
    constexpr uint32_t kEventFrames = 30;
    const MatchContext match(context);
    const auto decision = [&] { return load<uint32_t>(context.address + kContextPair); };
    const auto counts = [](uint32_t player) {
        const int32_t code = load<int8_t>(player + kPlayerCode);
        return kDecisionCounts + static_cast<uint32_t>(3 * code);
    };

    GuestFrame frame(20);    // three saved registers, pr and a local word
    const uint32_t followed = match.player(load<uint32_t>(decision() + kDecisionFocus));
    call_game(kLookupPoseIndices, followed);
    if (static_cast<uint8_t>(call_game<uint32_t>(kZoneCheck)) == 2) {
        const uint32_t state = match_state(context);
        store<int32_t>(state + kStateWord60, load<int32_t>(state + kStateWord60) + 1);
    }

    uint32_t wouldReachOut = 0;
    if (const uint32_t record = decision(); load<int8_t>(record + kDecisionKind) == 1) {
        const uint32_t player = match.player(load<uint32_t>(record + kDecisionPlayer));
        if (load<int8_t>(load<uint32_t>(player + kPlayerSideRecord) + kSideTotal) + 1 >= kOutSum) wouldReachOut = 1;
    }
    {
        const uint32_t record = decision();
        store<uint32_t>(frame[0], record);
        const int32_t started = load<int32_t>(record + kDecisionFrame);
        const int32_t timer = load<int32_t>(match_state(context) + kStateTimer);
        const int32_t kind = load<int8_t>(load<uint32_t>(frame[0]) + kDecisionKind);
        call_game(kClampSteps, kind, static_cast<int32_t>(static_cast<uint32_t>(started) - timer), wouldReachOut);
    }

    const uint32_t state = match_state(context);
    const int32_t left = load<int32_t>(state + kStateTimer);
    store<int32_t>(state + kStateTimer, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left != 0) {
        if (static_cast<uint8_t>(call_game<uint32_t>(kZoneCheck)) == 0) return;
        const int32_t timer = load<int32_t>(match_state(context) + kStateTimer);
        const int32_t started = load<int32_t>(decision() + kDecisionFrame);
        if (!(static_cast<int32_t>(static_cast<uint32_t>(started) - timer) > kMinFrames)) return;
    }

    {
        const uint32_t record = decision();
        const uint32_t player = match.player(load<uint32_t>(record + kDecisionPlayer));
        if (load<int8_t>(record + kDecisionKind) == 1) {
            const uint32_t count = counts(player) + 1;
            store<int8_t>(count, static_cast<int8_t>(load<int8_t>(count) + 1));
        } else if (load<int8_t>(decision() + kDecisionKind) == 2) {
            const uint32_t count = counts(player) + 2;
            store<int8_t>(count, static_cast<int8_t>(load<int8_t>(count) + 1));
        }
    }
    if (load<int32_t>(decision() + kDecisionFrame) < kRecentFrames &&
        load<int32_t>(match_state(context) + kStateWord60) == 0) {
        store<int32_t>(match_state(context) + kStateWord60, 1);
    }

    if (load<int16_t>(match_state(context) + kStateMode) != kModeDirect &&
        load<int32_t>(decision() + kPairPlayKind) == kSideDirect) {
        call_game(kSetPhase, kPhaseDirect);
    } else {
        const uint32_t sideRecord = load<uint32_t>(context.address + 0x18);
        store<uint32_t>(frame[0], sideRecord);
        const float z = load<float>(sideRecord + kSideRecordPoint + 4);
        const float x = load<float>(sideRecord + kSideRecordPoint);
        const int32_t code = load<int8_t>(followed + kPlayerCode);
        const uint32_t where = call_game<uint32_t>(kClassifyPoint, match.team(static_cast<uint32_t>(code)), x, z);
        const bool inside = (where & kClassifyMask) != 0;
        call_game(kSetPhase, inside ? kPhaseInside : kPhaseOutside);
        call_game(kCheckFlag);
        if (load<uint32_t>(kEventTimer) == kEventFrames) {
            call_game(kSetPhase, kPhaseEvent);
            store<uint32_t>(kEventTimer, 0);
            store<uint32_t>(kEvent, 0);
            store<uint32_t>(kPreviousEvent, inside ? kPhaseInside : kPhaseOutside);
        }
    }

    call_game(kStartStateClip, followed);
    store<uint32_t>(decision() + kDecisionLastTeam, load<uint32_t>(decision() + kDecisionTeam));
    store<uint32_t>(decision() + kDecisionLastPlayer, load<uint32_t>(decision() + kDecisionPlayer));
    store<int8_t>(decision() + kDecisionLastKind, load<int8_t>(decision() + kDecisionKind));
    if (load<int8_t>(decision() + kDecisionKind) == 0) return;

    const uint32_t record = decision();
    const uint32_t player = match.player(load<uint32_t>(record + kDecisionPlayer));
    store<uint32_t>(frame[0], player);
    const uint32_t sideRecord = load<uint32_t>(player + kPlayerSideRecord);
    const int8_t kind = load<int8_t>(record + kDecisionKind);
    store<int8_t>(sideRecord + kSideTotal, static_cast<int8_t>(load<int8_t>(sideRecord + kSideTotal) + kind));
    if (load<int8_t>(sideRecord + kSideTotal) >= kOutSum) {
        store<uint8_t>(sideRecord + kSideOut, 1);
        const uint32_t team = match.team(load<uint32_t>(decision() + kDecisionTeam));
        store<int8_t>(team + kTeamDecisions, static_cast<int8_t>(load<int8_t>(team + kTeamDecisions) + 1));
        if (load<int8_t>(decision() + kDecisionKind) == 1) {
            // A kind-1 decision that completes the sum counts as a kind 2.
            const uint32_t count = counts(load<uint32_t>(frame[0])) + 2;
            store<int8_t>(count, static_cast<int8_t>(load<int8_t>(count) + 1));
        }
    }
    store<int8_t>(decision() + kDecisionKind, 0);
}

// match_goal_step @0C0C0E20: step 0 of the window at 0C13A0F0, run once a goal is in. It refreshes the number display
// (marking it 2), clears the state bytes, the players and sprite layers 0, 1 and 5, hides the slot panels in the main
// mode and resets the HUD, nets, main sound and the clips of all 22 players. A goal side and a scorer being known, a
// scorer of the other side is kept in 0C2E4700 (outside mode 0, unless the match record's current side is the goal
// side) and the team opposite the goal side gets its goal counter bumped. Then the replay is prepared (0C0CDC92 for
// a pair word of 3; else replay_build_goal_record at stage 10 unless 0C29E16E is 1, otherwise 0C0CE3A8), the goal
// event added, the focus record re-initialised, and the goal music chosen with the engine word temporarily -2. In
// the case state +16 == 11 (pair word 2, no restart flag, stage 10), when the goal record's side is the scorer's
// team (div 11) and the goal counts, the goal-of-the-day points are shown and ten rounds of sound bytes queued for
// the side. Finally the step timer is set to 30 and the window's next step runs at once (a tail call). MACL is saved
// across it, as in the original, and the two stack words mirror the original's locals.
void goal_step(ContextPointer context) {
    constexpr uint8_t kDisplayPendingGoal = 2;
    constexpr int32_t kNone = -2;
    constexpr int32_t kPlayerCount = 22;
    constexpr int32_t kPairDirect = 3, kPairLeague = 2;
    constexpr int16_t kStateWord16Value = 11, kGoalStage = 10;
    constexpr uint32_t kStateWord16 = 16;
    constexpr uint32_t kSoundChannel = 11, kSoundBank = 4;
    constexpr uint32_t kTeamDivisor = 11;
    constexpr int32_t kQueueRounds = 10;
    constexpr int32_t kGoalFrames = 30;
    const MatchContext match(context);
    const auto pair = [&] { return load<uint32_t>(context.address + kContextPair); };
    uint32_t next;
    {
        SavedMacl macl;          // pushed on entry, popped before the tail call
        GuestFrame frame(40);    // six saved registers, pr, macl and two locals
        const uint32_t display = context.address + kContextDisplay;
        if (load<int8_t>(load<uint32_t>(display) + kDisplayShown) == 0) {
            store<uint8_t>(load<uint32_t>(display) + kDisplayPending, kDisplayPendingGoal);
            const uint32_t record = load<uint32_t>(display);
            store<uint32_t>(frame[0], record);
            const uint32_t value = load<uint32_t>(record + kDisplayValue);
            call_game(kFormatNumber, load<uint32_t>(frame[0]), value);
            call_game(kDisplayStep, load<uint32_t>(display));
        }
        call_game(kSetStateBytes, 0u, 0u, 0u, 0u);
        call_game(kResetPlayers);
        call_game(kClearLayerFlag0, 0u);
        call_game(kClearLayerFlag0, 1u);
        call_game(kClearLayerFlag0, 5u);
        if (load<int16_t>(match_state(context) + kStateMode) == kMainMode) {
            for (uint32_t slot = 0; slot < 2; ++slot) call_game(kHideSlotRect, load<uint32_t>(kPanelValue), slot, 0u);
            call_game(kPlacePanelSprites, load<uint32_t>(kPanelValue));
        }
        call_game(kPlaceScaledPanels);
        call_game(kResultText);
        call_game(kGoalNetReset);
        call_game(kSoundResetMain);
        for (int32_t index = 0; index < kPlayerCount; ++index) {
            call_game(kStartStateClip, match.player(static_cast<uint32_t>(index)));
        }

        // The goal: the side scored into and the scorer.
        bool scorerCounted = false;
        const int32_t goalSide = load<int32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldGoalSide);
        const int32_t scorer = load<int32_t>(pair() + kPairScorer);
        if (scorer != kNone && goalSide != kNone &&
            goalSide != load<int8_t>(load<uint32_t>(match.player(static_cast<uint32_t>(scorer)) + kPlayerSideRecord) +
                                     kSideCode)) {
            const MatchRecord record(context);
            if (load<int8_t>(record.address() + kRecordMode) == 0 &&
                load<int8_t>(record.address() + kRecordCurrentSide) != goalSide) {
                store<int32_t>(kLastScorer, load<int32_t>(pair() + kPairScorer));
            }
            scorerCounted = true;
            const uint32_t team = match.team(static_cast<uint32_t>(1 - goalSide));
            store<int8_t>(team + kTeamGoals, static_cast<int8_t>(load<int8_t>(team + kTeamGoals) + 1));
        }

        if (load<int32_t>(pair() + kPairPlayKind) == kPairDirect) {
            call_game(kReplayDirect);
        } else if (load<uint8_t>(kRestartFlag) != 1 &&
                   load<int16_t>(match_state(context) + kStateStage) == kGoalStage) {
            call_game(kBuildGoalRecord);
        } else {
            call_game(kReplayShort);
        }
        call_game(kAddEvent, 1u, 0u, 1u);
        call_game(kInitSlot, load<uint32_t>(context.address + kContextFocusRecord));

        // The goal music, chosen with the engine word set to -2.
        store<uint32_t>(frame[0], call_game<uint32_t>(kEngineWordGet));
        call_game(kEngineWordSet, static_cast<uint32_t>(kNone));
        uint32_t track;
        if (static_cast<uint8_t>(call_game<uint32_t>(kActiveSideReady)) != 0) {
            call_game(kLoadSound, 591u, kSoundChannel, kSoundBank);
            track = 66;
        } else if (scorerCounted) {
            call_game(kLoadSound, 465u, kSoundChannel, kSoundBank);
            track = 13;
        } else {
            const uint8_t bits = load<uint8_t>(kGoalKindBits);
            if (bits & 1) {
                call_game(kLoadSound, 468u, kSoundChannel, kSoundBank);
                track = 16;
            } else if (bits & 4) {
                call_game(kLoadSound, 467u, kSoundChannel, kSoundBank);
                track = 15;
            } else if (bits & 2) {
                call_game(kLoadSound, 466u, kSoundChannel, kSoundBank);
                track = 14;
            } else if (load<int32_t>(pair() + kPairPlayKind) != kPairLeague) {
                call_game(kLoadSound, 585u, kSoundChannel, kSoundBank);
                track = 60;
            } else if (load<int16_t>(match_state(context) + kStateStage) == kGoalStage) {
                call_game(kLoadSound, 464u, kSoundChannel, kSoundBank);
                track = 12;
            } else {
                call_game(kLoadSound, 587u, kSoundChannel, kSoundBank);
                track = 62;
            }
        }
        call_game(kPlayTrack, track);
        call_game(kEngineWordSet, load<uint32_t>(frame[0]));

        // The goal-of-the-day presentation (state +16 == 11 and pair word 2).
        const uint32_t pairRecord = pair();
        store<uint32_t>(frame[4], pairRecord);
        const int32_t scoringTeam = game_div(load<int32_t>(pairRecord + kPairScorer), kTeamDivisor);
        const uint32_t recordIndex = load<uint8_t>(kRecordIndex);
        const uint32_t state = match_state(context);
        store<uint32_t>(frame[0], state);
        const uint32_t goalRecord = kGoalRecords + multiply_u16(kGoalRecordSize, recordIndex);
        const auto recordSide = [&] { return bitfield_extract_s16(goalRecord + kGoalRecordSide, kGoalSideField); };
        const uint32_t team = static_cast<uint8_t>(scoringTeam);
        if (load<int16_t>(state + kStateWord16) == kStateWord16Value &&
            load<int32_t>(load<uint32_t>(frame[4]) + kPairPlayKind) == kPairLeague &&
            load<int8_t>(kRestartFlag) == 0 &&
            load<int16_t>(load<uint32_t>(frame[0]) + kStateStage) == kGoalStage &&
            (load<uint8_t>(MatchRecord(context).address() + kRecordMode) == 1 ||
             static_cast<uint32_t>(load<int8_t>(MatchRecord(context).address() + kRecordCurrentSide)) == team ||
             call_game<int32_t>(kClearToScore) == 1) &&
            recordSide() == team) {
            const bool newBest = call_game<int32_t>(kClearToScore) == 0 &&
                                 load<int32_t>(kGoalPoints) == load<int16_t>(kGoalOfDayBest) &&
                                 load<int16_t>(kGoalOfDayBest) > 0;
            call_game(kShowGoalPoints, load<uint32_t>(kGoalPoints), newBest ? 1u : 0u);
            for (int32_t round = 0; round < kQueueRounds; ++round) {
                call_game(kQueuePattern, recordSide(), 1u);
                call_game(kQueueBytes, recordSide(), 10u, 0u);
                const uint32_t matchRecord = load<uint32_t>(context.address + kContextMatchRecord);
                const uint32_t side = recordSide();
                const uint32_t goals = load<uint8_t>(MatchRecord(matchRecord).slot_at(side) + kSlotRecordGoals);
                call_game(kQueueStub, recordSide(), 1u, goals);
                call_game(kQueueBytes, recordSide(), 10u, 0u);
            }
        }

        store<int32_t>(match_state(context) + kStateTimer, kGoalFrames);
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t index = load<int16_t>(match_state(context) + kStateStep);
        next = load<uint32_t>(kGoalSteps + 4 * static_cast<uint32_t>(index));
    }
    tail_call_game(next);
}

// match_goal_records_step @0C0C2110: step 1 of the window at 0C13A100. Counts the phase frames and, on frame 210,
// clears byte +1 of every player record. Then runs a replay playback frame (replay_playback_step); when the playback
// ended it raises the end request for kinds 5 and 8, re-initialises the context's slot record and steps to the next
// record index: on the 13th the sequence ends (end request again), otherwise the next record's event is added (a tail
// call). The counter and the index are re-read from memory after each store, as the original does. The result is what
// the original leaves in r0 (the dispatcher ignores it).
uint32_t goal_records_step(ContextPointer context) {
    constexpr uint16_t kClearFrame = 210;
    constexpr int16_t kKindA = 5, kKindB = 8;
    constexpr uint8_t kRecordCount = 13;
    uint32_t index;
    {
        GuestFrame frame(8);    // saved register and pr
        store<int16_t>(kFrameCounter, static_cast<int16_t>(load<int16_t>(kFrameCounter) + 1));
        if (static_cast<uint16_t>(load<int16_t>(kFrameCounter)) == kClearFrame) {
            uint32_t entry = kPlayerPointers;
            do {
                const uint32_t player = load<uint32_t>(entry);
                entry += 4;
                store<uint8_t>(player + kPlayerFlag, 0);
            } while (entry < kPlayerPointersEnd);
        }
        const uint32_t ended = call_game<uint32_t>(kPlaybackStep);
        if (ended == 0) return ended;

        const int16_t kind = load<int16_t>(MatchContext(context).match_state() + kStateMode);
        if (kind == kKindA || kind == kKindB) store<uint32_t>(kRequestWord, 1);
        call_game(kInitSlot, load<uint32_t>(context.address + kContextFocusRecord));
        const uint8_t next = static_cast<uint8_t>(load<int8_t>(kRecordIndex) + 1);
        store<uint8_t>(kRecordIndex, next);
        if (next == kRecordCount) {
            store<uint32_t>(kRequestWord, 1);
            return kRecordCount;
        }
        index = load<uint8_t>(kRecordIndex);
    }
    return tail_call_game<uint32_t>(kAddEvent, 1u, index, 0u);
}

namespace {

// The window of the handler table that starts with match_timed_restart_step (the dispatcher of the mode is
// match_mode_jump_0c0904).
constexpr uint32_t kTimedRestartSteps = 0x0C13A0E0;

}  // namespace

// match_timed_restart_step: step 0 of the window at 0C13A0E0. Sets the four state bytes to 1, refreshes the panel (in
// match mode 3, the state's +4), restarts the match, counts statistic 4 for the team of the controller's +0x18 record
// (byte +8), sets the pair owner's word +0 (0C2E208C) to 8 and the step timer to 360, and runs the window's next
// step at once (a tail call).
void timed_restart_step(ContextPointer context) {
    constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
    constexpr uint32_t kUpdatePanel = 0x0C09AACE;        // hud_update_panel(value)
    constexpr uint32_t kSetupRestart = 0x0C0C816E;       // match_setup_restart()
    constexpr uint32_t kTeamStatInc04 = 0x0C0E88FE;      // team_stat_inc_04(team)
    constexpr uint32_t kPairOwner = 0x0C2E208C;          // word: the record the levels are kept for (levels.cpp)
    constexpr uint32_t kFlaggedState = 0x18, kFlaggedTeam = 8;
    constexpr uint32_t kOwnerState = 8;
    constexpr int32_t kTimer = 360;
    uint32_t next;
    {
        GuestFrame frame(4);    // saved pr
        call_game(kSetStateBytes, 1, 1, 1, 1);
        if (load<int16_t>(match_state(context) + kStateMode) == kMainMode) {
            call_game(kUpdatePanel, load<uint32_t>(kPanelValue));
        }
        call_game(kSetupRestart);
        call_game(kTeamStatInc04, load<uint8_t>(load<uint32_t>(context.address + kFlaggedState) + kFlaggedTeam));
        store<uint32_t>(load<uint32_t>(kPairOwner), kOwnerState);
        store<int32_t>(match_state(context) + kStateTimer, kTimer);
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t index = load<int16_t>(match_state(context) + kStateStep);
        next = load<uint32_t>(kTimedRestartSteps + 4 * static_cast<uint32_t>(index));
    }
    tail_call_game(next);
}

// match_timed_restart_wait_step: step 1 of the window at 0C13A0E0. The player concerned is the match object whose index
// is the word +792 of the record the controller's +0x18 record points at (its word +120 non-zero hides the minute
// marker); his halfword +68 picks a record of the controller's +0x38 table. Shows the minute marker for the team (+0x18
// record's byte +8) and the step timer; when that record's byte +16 is 16, moves to phase 2, sets the flags pair (1,
// 78) of the controller's +0x1C record and clears the player card and the stat boxes. Then the step timer counts down
// to -60 (only while it is positive or the word at the controller's +0x10 record is non-zero, otherwise the step ends
// at once); at the end the player's slot record (+3328) gets byte +23 = 2 and player_refresh_slot_table(slot, 5)
// runs as a tail call.
void timed_restart_wait_step(ContextPointer context) {
    constexpr uint32_t kDrawMinuteMarker = 0x0C0EA90C;   // hud_draw_minute_marker(team, frames)
    constexpr uint32_t kSetFlagsPair = 0x0C078BA8;       // player_set_flags_pair(record, flag, value)
    constexpr uint32_t kClearPlayerCard = 0x0C0EAA64;    // hud_clear_player_card()
    constexpr uint32_t kClearStatBoxes = 0x0C0EA7D4;     // hud_clear_stat_boxes()
    constexpr uint32_t kRefreshSlotTable = 0x0C0E7654;   // player_refresh_slot_table(slot, kind)
    constexpr uint32_t kFlaggedState = 0x18, kFlaggedTeam = 8;
    constexpr uint32_t kActionState = 0x10, kFlagsRecord = 0x1C, kKindTable = 0x38, kObjects = 196;
    constexpr uint32_t kPlayerIndex = 792, kMarkerHidden = 120;   // words of the +0x18 record's own record
    constexpr uint32_t kObjectKind = 68, kObjectSlotRecord = 3328;
    constexpr uint32_t kKindByte = 16;
    constexpr uint8_t kKindLeavesPlay = 16;
    constexpr uint32_t kPhase = 2, kFlag = 1, kFlagValue = 78;
    constexpr uint32_t kSlotByte23 = 23;
    constexpr uint8_t kSlotByte23Value = 2;
    constexpr uint32_t kRefreshKind = 5;
    constexpr int32_t kTimerEnd = -60;
    const uint32_t holder = load<uint32_t>(load<uint32_t>(context.address + kFlaggedState));
    const auto player_object = [&] {
        return load<uint32_t>(context.address + kObjects + 4 * load<uint32_t>(holder + kPlayerIndex));
    };
    uint32_t slot;
    {
        // Saved r13, pr and a local (the kind record).
        GuestFrame frame(12);
        const int32_t kind = load<int16_t>(player_object() + kObjectKind);
        const uint32_t kindRecord = load<uint32_t>(load<uint32_t>(context.address + kKindTable) + 4 * kind);
        if (load<uint32_t>(holder + kMarkerHidden) == 0) {
            const int32_t team = load<int8_t>(load<uint32_t>(context.address + kFlaggedState) + kFlaggedTeam);
            call_game(kDrawMinuteMarker, team, load<uint32_t>(match_state(context) + kStateTimer));
        }
        if (load<uint8_t>(kindRecord + kKindByte) == kKindLeavesPlay) {
            call_game(kSetPhase, kPhase);
            call_game(kSetFlagsPair, load<uint32_t>(context.address + kFlagsRecord), kFlag, kFlagValue);
            call_game(kClearPlayerCard);
            call_game(kClearStatBoxes);
        }
        const uint32_t state = match_state(context);
        const bool counting = load<int32_t>(state + kStateTimer) > 0 ||
                              load<uint32_t>(load<uint32_t>(context.address + kActionState)) != 0;
        if (counting) {
            const int32_t timer = load<int32_t>(state + kStateTimer);
            store<int32_t>(state + kStateTimer, timer - 1);
            if (timer > kTimerEnd) return;
        }
        slot = load<uint32_t>(player_object() + kObjectSlotRecord);
        store<uint8_t>(slot + kSlotByte23, kSlotByte23Value);
    }
    tail_call_game(kRefreshSlotTable, slot, kRefreshKind);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BF05C, match_restart_step, game::match::restart_step)
VS2_GAME_FUNCTION(0x0C0C0432, match_pair_decision_step, game::match::decision_step)
VS2_GAME_FUNCTION(0x0C0C0E20, match_goal_step, game::match::goal_step)
VS2_GAME_FUNCTION(0x0C0C2110, match_goal_records_step, game::match::goal_records_step)
VS2_GAME_FUNCTION(0x0C0C0920, match_timed_restart_step, game::match::timed_restart_step)
VS2_GAME_FUNCTION(0x0C0C09AC, match_timed_restart_wait_step, game::match::timed_restart_wait_step)
