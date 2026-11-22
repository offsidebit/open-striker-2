// The sequence of the handler window at 0C13A294 (run by match_mode_jump_0c6c74, see match_calls.cpp), shown when a
// match is over: a jingle chosen by the result, the team statistics table over the cleared sprite layers, and the goal
// replays, after which the match moves on to its next phase. Each step works on the match state (the controller's
// +0x34 record): its s16 +0x14 is the step, its s32 +0x20 the step timer.
#include <cstdint>
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kResultSteps = 0x0C13A294;

constexpr uint32_t kStateKind = 0x08;                // match state: s16 match mode
constexpr uint32_t kStateStep = 0x14;                // match state: s16
constexpr uint32_t kStateWord28 = 0x1C;              // match state: s32
constexpr uint32_t kStateTimer = 0x20;               // match state: s32
constexpr uint32_t kStateWord84 = 84;                // match state: s32, 1 asks for sub_0c0bd6d4 once

// Controller fields.
constexpr uint32_t kContextMatchRecord = 0x0C;
constexpr uint32_t kContextMotionRecord = 0x1C;
constexpr uint32_t kContextDisplay = 0x24;           // the HUD display record
constexpr uint32_t kContextObjects = 196;            // 26 pointers to the match objects, the 22 players first

// Match record fields.
constexpr uint32_t kRecordCurrent = 10;              // s8 current side
constexpr uint32_t kRecordRound = 11;                // u8, 0..4 and beyond
constexpr uint32_t kRecordByte33 = 33;               // u8

constexpr uint32_t kSetPhase = 0x0C0BD8FA;           // match_set_phase_0c0bd8fa(phase)
constexpr uint32_t kScreenFadeReset = 0x0C08F618;    // screen_fade_reset()
constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;    // screen_fade_start(kind, frames)
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }
uint32_t match_record(ContextPointer context) { return load<uint32_t>(context.address + kContextMatchRecord); }

void count_step_on(ContextPointer context) {
    const uint32_t step = match_state(context) + kStateStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
}

// Clears flag 0 of the sprite layers 0, 1, 2, 3 and 5.
void clear_result_layers() {
    for (const uint32_t layer : {0u, 1u, 2u, 3u, 5u}) call_game(kClearLayerFlag0, layer);
}

}  // namespace

// snd_load_result_jingle: loads the jingle `sound` on channel 11 (bank 4) with the engine word held at -2; when the
// load answers 3 (no room), channels 10 and 9 are released and the load is tried once more. The engine word is restored
// by a tail call.
void load_result_sound(uint32_t sound) {
    constexpr uint32_t kEngineWordGet = 0x0C1230DA;     // engine_word_0c1aa854_get()
    constexpr uint32_t kEngineWordSet = 0x0C1230E0;     // engine_word_0c1aa854_set(value)
    constexpr uint32_t kLoadSound = 0x0C1246BC;         // snd_channel_load_sound(id, channel, bank)
    constexpr uint32_t kReleaseChannel = 0x0C124834;    // snd_channel_release(channel)
    constexpr int32_t kHeldWord = -2;
    constexpr uint32_t kChannel = 11, kBank = 4, kFirstFreed = 10, kSecondFreed = 9;
    constexpr int32_t kNoRoom = 3;
    uint32_t saved;
    {
        GuestFrame frame(12);   // saved pr and two locals
        saved = call_game<uint32_t>(kEngineWordGet);
        call_game(kEngineWordSet, kHeldWord);
        if (call_game<int32_t>(kLoadSound, sound, kChannel, kBank) == kNoRoom) {
            call_game(kReleaseChannel, kFirstFreed);
            call_game(kReleaseChannel, kSecondFreed);
            call_game(kLoadSound, sound, kChannel, kBank);
        }
    }
    tail_call_game(kEngineWordSet, saved);
}

// match_result_jingle_step: step 0. On timer frame 65 plays the result jingle: when the active side is ready and the
// match record's byte +33 is clear, sound 583 with track 58; otherwise by the ratings of the two sides in the row of
// the record's round (+11, minus 1, kept within 0..4), the current side's rating (as a byte) against the other side's
// plus 4: with byte +33 = 1, or in rounds 0 and 1, a clear lead gives 470/18 and anything else 469/17; round 2:
// 471/19 or 469/17; round 3: 472/20; round 4: 473/21; later rounds 474/22 (sound/track). Then command 8, sound
// effect 109 and a fade reset. The timer then counts down; when it reaches zero the motion record's byte +206 is
// set to 255 and the step counted on.
void result_jingle_step(ContextPointer context) {
    constexpr uint32_t kActiveSideReady = 0x0C0AD388;   // match_active_side_ready() -> u8
    constexpr uint32_t kLoadJingle = 0x0C0C6CC4;        // snd_load_result_jingle(sound)
    constexpr uint32_t kPlayTrack = 0x0C115FE4;         // snd_play_track(track)
    constexpr uint32_t kRowRating = 0x0C0CD338;         // hud_team_row_rating(row, side)
    constexpr uint32_t kSoundCue8 = 0x0C115F4A;         // snd_cue_cmd_8()
    constexpr uint32_t kPlaySoundB = 0x0C116052;        // snd_play_se_b(effect)
    constexpr int32_t kJingleFrame = 65;
    constexpr int32_t kLastRow = 4, kLeadMargin = 4;
    constexpr uint8_t kByte33Set = 1;
    constexpr uint32_t kEffect = 109;
    constexpr uint32_t kMotionByte206 = 206;
    constexpr uint8_t kMotionByte206Value = 255;
    struct Jingle {
        uint32_t sound, track;
    };
    constexpr Jingle kReady{583, 58}, kNoLead{469, 17}, kLead{470, 18}, kRound2Lead{471, 19};
    constexpr Jingle kRound3{472, 20}, kRound4{473, 21}, kLater{474, 22};
    {
        // Saved r12, r13, pr and a local.
        GuestFrame frame(16);
        if (load<int32_t>(match_state(context) + kStateTimer) == kJingleFrame) {
            Jingle jingle;
            if ((call_game<uint32_t>(kActiveSideReady) & 0xFF) != 0 &&
                load<int8_t>(match_record(context) + kRecordByte33) == 0) {
                jingle = kReady;
            } else {
                const uint32_t record = match_record(context);
                int32_t row = static_cast<int32_t>(load<uint8_t>(record + kRecordRound)) - 1;
                if (row < 0) {
                    row = 0;
                } else if (row > kLastRow) {
                    row = kLastRow;
                }
                const int32_t current = load<int8_t>(record + kRecordCurrent);
                const int8_t own = static_cast<int8_t>(call_game<int32_t>(kRowRating, row, current));
                const int32_t other = 1 - load<int8_t>(match_record(context) + kRecordCurrent);
                const int8_t otherPlus = static_cast<int8_t>(call_game<int32_t>(kRowRating, row, other) + kLeadMargin);
                const bool lead = own > otherPlus;
                if (load<uint8_t>(match_record(context) + kRecordByte33) == kByte33Set) {
                    jingle = lead ? kLead : kNoLead;
                } else {
                    switch (load<uint8_t>(match_record(context) + kRecordRound)) {
                    case 0:
                    case 1: jingle = lead ? kLead : kNoLead; break;
                    case 2: jingle = lead ? kRound2Lead : kNoLead; break;
                    case 3: jingle = kRound3; break;
                    case 4: jingle = kRound4; break;
                    default: jingle = kLater; break;
                    }
                }
            }
            call_game(kLoadJingle, jingle.sound);
            call_game(kPlayTrack, jingle.track);
            call_game(kSoundCue8);
            call_game(kPlaySoundB, kEffect);
            call_game(kScreenFadeReset);
        }
    }
    const uint32_t state = match_state(context);
    const int32_t timer = load<int32_t>(state + kStateTimer) - 1;
    store<int32_t>(state + kStateTimer, timer);
    if (timer != 0) return;
    store<uint8_t>(load<uint32_t>(context.address + kContextMotionRecord) + kMotionByte206, kMotionByte206Value);
    count_step_on(context);
}

// match_result_table_step: step 1. Runs sub_0c0bd6d4 once when the state's word +84 or the word at 0C25B780 is 1
// (clearing +84), shows the display (code 2) unless it is already shown, clears the four state bytes, resets the power
// gauge, clears flag 0 of the sprite layers, places the scaled panels and sprite 19389 at (26, 47) on layer 0; outside
// match mode 6 draws the team statistics panel of the bytes at 0C2E674C..0C2E674E at (62, 10); draws the table
// corners (1), starts the state clip of the 22 players, runs replay_prepare_goal_replays and sub_0c0d2ab8 on the motion
// record, sets the step timer to 65 and goes straight on to the next step.
void result_table_step(ContextPointer context) {
    constexpr uint32_t kOnceRoutine = 0x0C0BD6D4;       // match_switch_sides()
    constexpr uint32_t kApplyClock = 0x0C09311C;        // hud_display_apply_clock(display, value)
    constexpr uint32_t kDisplayStep = 0x0C093C18;       // hud_display_state_step(display)
    constexpr uint32_t kSetStateBytes = 0x0C0C85FA;     // match_set_state_bytes(a, b, c, d)
    constexpr uint32_t kResetPowerGauge = 0x0C08E41C;   // hud_reset_power_gauge()
    constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E; // hud_place_scaled_panels()
    constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame)
    constexpr uint32_t kTeamStatsPanel = 0x0C0EB610;    // hud_draw_team_stats_panel(row, a, b, c, [x], [y])
    constexpr uint32_t kDrawCorners = 0x0C0CC788;       // hud_table_draw_corners(kind)
    constexpr uint32_t kStartStateClip = 0x0C0E0234;    // player_start_state_clip(player)
    constexpr uint32_t kReplayPrepare = 0x0C0D05DA;     // replay_prepare_goal_replays()
    constexpr uint32_t kMotionRoutine = 0x0C0D2AB8;     // player_init_goal_replay_slot(record)
    constexpr uint32_t kOnceRequest = 0x0C25B780;       // u32
    constexpr int32_t kAskOnce = 1;
    constexpr uint32_t kDisplayValue = 168, kDisplayCode = 172, kDisplayShown = 173;
    constexpr uint8_t kResultCode = 2;
    constexpr uint32_t kBadgeLayer = 0, kBadgeX = 26, kBadgeY = 47, kBadgeFrame = 19389;
    constexpr int16_t kModeWithoutTable = 6;
    constexpr uint32_t kStatsRow = 0x0C2E674C, kStatsFirst = 0x0C2E674D, kStatsSecond = 0x0C2E674E;   // u8 each
    constexpr uint32_t kStatsX = 62, kStatsY = 10;
    constexpr uint32_t kCornersKind = 1;
    constexpr uint32_t kPlayersEnd = 88;                // 22 player pointers
    constexpr int32_t kTimer = 65;
    uint32_t next;
    {
        // Saved r11..r13, pr and a local.
        GuestFrame frame(20);
        if (load<int32_t>(match_state(context) + kStateWord84) == kAskOnce || load<int32_t>(kOnceRequest) == kAskOnce) {
            store<int32_t>(match_state(context) + kStateWord84, 0);
            call_game(kOnceRoutine);
        }
        if (load<int8_t>(load<uint32_t>(context.address + kContextDisplay) + kDisplayShown) == 0) {
            store<uint8_t>(load<uint32_t>(context.address + kContextDisplay) + kDisplayCode, kResultCode);
            const uint32_t display = load<uint32_t>(context.address + kContextDisplay);
            call_game(kApplyClock, display, load<uint32_t>(display + kDisplayValue));
            call_game(kDisplayStep, load<uint32_t>(context.address + kContextDisplay));
        }
        call_game(kSetStateBytes, 0, 0, 0, 0);
        call_game(kResetPowerGauge);
        clear_result_layers();
        call_game(kPlaceScaledPanels);
        call_game(kSpriteAlloc, kBadgeLayer, kBadgeX, kBadgeY, kBadgeFrame);
        if (load<int16_t>(match_state(context) + kStateKind) != kModeWithoutTable) {
            const uint32_t first = load<uint8_t>(kStatsFirst);
            const uint32_t second = load<uint8_t>(kStatsSecond);
            const uint32_t row = load<uint8_t>(kStatsRow);
            PushedWords position{kStatsY, kStatsX};
            call_game(kTeamStatsPanel, row, first, second, 0);
        }
        call_game(kDrawCorners, kCornersKind);
        for (uint32_t offset = 0; offset < kPlayersEnd; offset += 4) {
            call_game(kStartStateClip, load<uint32_t>(context.address + kContextObjects + offset));
        }
        call_game(kReplayPrepare);
        call_game(kMotionRoutine, load<uint32_t>(context.address + kContextMotionRecord));
        store<int32_t>(match_state(context) + kStateTimer, kTimer);
        count_step_on(context);
        const int32_t index = load<int16_t>(match_state(context) + kStateStep);
        next = load<uint32_t>(kResultSteps + 4 * static_cast<uint32_t>(index));
    }
    tail_call_game(next);
}

// match_result_replay_step: step 2, the goal replays. The step timer counts down while replay_goals_step plays the
// replays; the sequence ends when it answers non-zero, or when a side can score and the timer has gone negative. Then
// flag 0 of the sprite layers is cleared and:
// * with a match mode set (state +8): phase 21, a fade of kind 2 over 30 frames, the timer at 32 and sound
//   command 12 with 30 (a tail call);
// * when the match record's round (+11) is 4 or beyond: the timer at 16 and phase 13 (a tail call);
// * otherwise the match's asset groups are released (10 and the one listed for 0C2DCEB8), the banners reset,
//   slot 1 selected, the state's word +0x1C set to 20 and player_init_state_b run on the motion record (a tail
//   call).
void result_replay_step(ContextPointer context) {
    constexpr uint32_t kReplayStep = 0x0C0D06E4;        // replay_goals_step() -> non-zero when the replays are over
    constexpr uint32_t kSideCanScore = 0x0C0D1DA0;      // match_side_can_score()
    constexpr uint32_t kSoundCue12 = 0x0C115F88;        // snd_cue_cmd_12(value)
    constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C; // asset_group_release_all(group)
    constexpr uint32_t kResetBanners = 0x0C09A9AA;      // hud_reset_banners()
    constexpr uint32_t kSelectSlot = 0x0C09A972;        // match_select_slot(slot)
    constexpr uint32_t kInitStateB = 0x0C077CA4;        // player_init_state_b(record)
    constexpr uint32_t kGroupIndex = 0x0C2DCEB8;        // u32
    constexpr uint32_t kGroupTable = 0x0C165254;        // u32 asset group per index
    constexpr uint32_t kMatchAssetGroup = 10;
    constexpr uint32_t kModePhase = 21, kFadeKind = 2, kFadeFrames = 30, kCueValue = 30;
    constexpr int32_t kModeTimer = 32;
    constexpr uint8_t kLastRound = 4;
    constexpr uint32_t kRoundPhase = 13;
    constexpr int32_t kRoundTimer = 16;
    constexpr uint32_t kNextSlot = 1;
    constexpr int32_t kWord28Value = 20;
    enum class Exit { kNone, kSoundCue, kPhaseChange, kInitState };
    Exit exit = Exit::kNone;
    {
        // Saved r13 and pr.
        GuestFrame frame(8);
        const uint32_t state = match_state(context);
        store<int32_t>(state + kStateTimer, load<int32_t>(state + kStateTimer) - 1);
        if (call_game<int32_t>(kReplayStep) == 0) {
            if (call_game<int32_t>(kSideCanScore) == 0) return;
            if (load<int32_t>(match_state(context) + kStateTimer) >= 0) return;
        }
        clear_result_layers();
        if (load<int16_t>(match_state(context) + kStateKind) != 0) {
            call_game(kSetPhase, kModePhase);
            call_game(kScreenFadeReset);
            call_game(kScreenFadeStart, kFadeKind, kFadeFrames);
            store<int32_t>(match_state(context) + kStateTimer, kModeTimer);
            exit = Exit::kSoundCue;
        } else if (load<uint8_t>(match_record(context) + kRecordRound) == kLastRound ||
                   load<uint8_t>(match_record(context) + kRecordRound) > kLastRound) {
            store<int32_t>(match_state(context) + kStateTimer, kRoundTimer);
            exit = Exit::kPhaseChange;
        } else {
            call_game(kReleaseAssetGroup, kMatchAssetGroup);
            call_game(kReleaseAssetGroup, load<uint32_t>(kGroupTable + 4 * load<uint32_t>(kGroupIndex)));
            call_game(kResetBanners);
            call_game(kSelectSlot, kNextSlot);
            store<int32_t>(match_state(context) + kStateWord28, kWord28Value);
            exit = Exit::kInitState;
        }
    }
    switch (exit) {
    case Exit::kSoundCue: tail_call_game(kSoundCue12, kCueValue); return;
    case Exit::kPhaseChange: tail_call_game(kSetPhase, kRoundPhase); return;
    case Exit::kInitState:
        tail_call_game(kInitStateB, load<uint32_t>(context.address + kContextMotionRecord));
        return;
    case Exit::kNone: return;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C6CC4, snd_load_result_jingle, game::match::load_result_sound)
VS2_GAME_FUNCTION(0x0C0C6D06, match_result_jingle_step, game::match::result_jingle_step)
VS2_GAME_FUNCTION(0x0C0C6E78, match_result_table_step, game::match::result_table_step)
VS2_GAME_FUNCTION(0x0C0C6FC8, match_result_replay_step, game::match::result_replay_step)
