// The penalty shootout: the steps of the handler window at 0C13A26C (run by match_mode_jump_penalty_shootout, see
// match_calls.cpp; names.txt calls its sixth step pk_shootout_after_kick) and the routines they share. Each step works
// on the match state (the controller's +0x34 record): its s16 +0x14 is the step, its s32 +0x20 the step timer. A step
// that finishes increments the step and, for some, runs the window's next entry at once (a tail call).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kShootoutSteps = 0x0C13A26C;

constexpr uint32_t kStateStep = 0x14;                // match state: s16
constexpr uint32_t kStateTimer = 0x20;               // match state: s32
constexpr uint32_t kStateWord84 = 84;                // match state: s32, 1 asks for sub_0c0bd6d4 once

// Controller fields.
constexpr uint32_t kContextPlayBlock = 0x08;         // words +44/+48: the two sides' team indices
constexpr uint32_t kContextMatchRecord = 0x0C;
constexpr uint32_t kContextFlaggedState = 0x18;      // bytes +8/+9: the two sides' team indices
constexpr uint32_t kContextSoundRecord = 0x20;       // byte +0: a code, byte +10: an asset group index
constexpr uint32_t kContextDisplay = 0x24;           // the HUD display record

constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;    // screen_fade_start(kind, frames)
constexpr uint32_t kPairOwner = 0x0C2E208C;          // word: the record the crowd levels are kept for (levels.cpp)
constexpr uint32_t kEvent = 0x0C2E4720, kEventTimer = 0x0C2E4724, kEventWord = 0x0C2E4728;   // u32 each

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

// Counts the step on and returns the window's handler for it.
uint32_t advance_step(ContextPointer context) {
    const uint32_t step = match_state(context) + kStateStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    const int32_t index = load<int16_t>(match_state(context) + kStateStep);
    return load<uint32_t>(kShootoutSteps + 4 * static_cast<uint32_t>(index));
}

}  // namespace

// pk_shootout_intro_step: step 0. Resets slot positions 2 and 3 and the match record's byte +9, then acts on three
// frames of the step timer: at 30 the screen fade restarts (kind 2, 15 frames); at 14 the sprite flags are cleared, the
// players take the mode of the code in the controller's +0x20 record (its byte +0) and the asset group of its byte
// +10 (stored at 0C2DCEB8, looked up in 0C165254) is loaded; at 13 the scaled panels are placed. When the timer had
// run out the step ends with a fade of kind 3 over 20 frames (a tail call).
void shootout_intro_step(ContextPointer context) {
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;   // gfx_set_slot_position(slot, x, y)
    constexpr uint32_t kScreenFadeReset = 0x0C08F618;   // screen_fade_reset()
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;  // util_thunk_122cc0()
    constexpr uint32_t kSetModeFromCode = 0x0C0F9590;   // player_set_mode_from_code(record, code)
    constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(group)
    constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E; // hud_place_scaled_panels()
    constexpr uint32_t kGroupIndex = 0x0C2DCEB8;        // u32
    constexpr uint32_t kGroupTable = 0x0C165254;        // u32 asset group per index
    constexpr uint32_t kRecordByte9 = 9, kAssetGroupByte = 10;
    constexpr int32_t kFadeFrame = 30, kModeFrame = 14, kPanelFrame = 13;
    constexpr uint32_t kFadeIn = 2, kFadeInFrames = 15, kFadeOut = 3, kFadeOutFrames = 20;
    {
        GuestFrame frame(8);    // saved pr and a local
        call_game(kSetSlotPosition, 2, 0, 0);
        call_game(kSetSlotPosition, 3, 0, 0);
        store<uint8_t>(load<uint32_t>(context.address + kContextMatchRecord) + kRecordByte9, 0);
        switch (load<int32_t>(match_state(context) + kStateTimer)) {
        case kFadeFrame:
            call_game(kScreenFadeReset);
            call_game(kScreenFadeStart, kFadeIn, kFadeInFrames);
            break;
        case kModeFrame: {
            call_game(kClearSpriteFlags);
            const uint32_t record = load<uint32_t>(context.address + kContextSoundRecord);
            call_game(kSetModeFromCode, record, static_cast<int32_t>(load<int8_t>(record)));
            const uint32_t groupRecord = load<uint32_t>(context.address + kContextSoundRecord);
            const uint32_t group = load<uint8_t>(groupRecord + kAssetGroupByte);
            store<uint32_t>(kGroupIndex, group);
            call_game(kAssetSlotUpdate, load<uint32_t>(kGroupTable + 4 * group));
            break;
        }
        case kPanelFrame:
            call_game(kPlaceScaledPanels);
            break;
        default:
            break;
        }
        const uint32_t state = match_state(context);
        const int32_t timer = load<int32_t>(state + kStateTimer);
        store<int32_t>(state + kStateTimer, timer - 1);
        if (timer != 0) return;
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    }
    tail_call_game(kScreenFadeStart, kFadeOut, kFadeOutFrames);
}

// pk_shootout_setup_step: step 1. Runs sub_0c0bd6d4 once when the state's word +84 is 1 (clearing it), sets the four
// state bytes to 1, resets the power gauge, runs sub_0c0f4a92, draws the match info, the side count and the team
// scores, sets the play block's words +44/+48 to 0 and 1, runs sub_0c0f48bc on the controller's +0x18 record, refreshes
// the players' poses, plays sound 100 and goes straight on to the next step.
void shootout_setup_step(ContextPointer context) {
    constexpr uint32_t kOnceRoutine = 0x0C0BD6D4;       // match_switch_sides()
    constexpr uint32_t kResetPowerGauge = 0x0C08E41C;   // hud_reset_power_gauge()
    constexpr uint32_t kShootoutRoutine = 0x0C0F4A92;   // pk_shootout_draw_panel()
    constexpr uint32_t kDrawMatchInfo = 0x0C0E928C;     // hud_draw_match_info()
    constexpr uint32_t kDrawSideCount = 0x0C0EADFA;     // hud_draw_side_count()
    constexpr uint32_t kDrawTeamScores = 0x0C0AD314;    // hud_draw_team_scores()
    constexpr uint32_t kFlaggedRoutine = 0x0C0F48BC;    // ai_build_side_lists(record)
    constexpr uint32_t kRefreshPoses = 0x0C092784;      // player_refresh_poses()
    constexpr uint32_t kPlaySoundB = 0x0C116052;        // snd_play_se_b(effect)
    constexpr uint32_t kPlayFirst = 44, kPlaySecond = 48;
    constexpr int32_t kAskOnce = 1;
    constexpr uint32_t kSound = 100;
    uint32_t next;
    {
        GuestFrame frame(4);    // saved pr
        if (load<int32_t>(match_state(context) + kStateWord84) == kAskOnce) {
            store<int32_t>(match_state(context) + kStateWord84, 0);
            call_game(kOnceRoutine);
        }
        call_game(kSetStateBytes, 1, 1, 1, 1);
        call_game(kResetPowerGauge);
        call_game(kShootoutRoutine);
        call_game(kDrawMatchInfo);
        call_game(kDrawSideCount);
        call_game(kDrawTeamScores);
        store<uint32_t>(load<uint32_t>(context.address + kContextPlayBlock) + kPlayFirst, 0);
        store<uint32_t>(load<uint32_t>(context.address + kContextPlayBlock) + kPlaySecond, 1);
        call_game(kFlaggedRoutine, load<uint32_t>(context.address + kContextFlaggedState));
        call_game(kRefreshPoses);
        call_game(kPlaySoundB, kSound);
        next = advance_step(context);
    }
    tail_call_game(next);
}

// pk_shootout_restart_step: step 2. Restarts the match, clears the three event words (0C2E4720..0C2E4728), sets the
// pair owner's word +0 to 15 and the step timer to 30, and goes straight on to the next step.
void shootout_restart_step(ContextPointer context) {
    constexpr uint32_t kSetupRestart = 0x0C0C816E;      // match_setup_restart()
    constexpr uint32_t kOwnerState = 15;
    constexpr int32_t kTimer = 30;
    uint32_t next;
    {
        GuestFrame frame(4);    // saved pr
        call_game(kSetupRestart);
        store<uint32_t>(kEvent, 0);
        store<uint32_t>(kEventTimer, 0);
        store<uint32_t>(kEventWord, 0);
        store<uint32_t>(load<uint32_t>(kPairOwner), kOwnerState);
        store<int32_t>(match_state(context) + kStateTimer, kTimer);
        next = advance_step(context);
    }
    tail_call_game(next);
}

// pk_shootout_ready_step: step 3. On timer frame 30 sets the state bytes (1, 1, 1, 0), clears the ball state and,
// unless the display is already shown (byte +173), refreshes it: byte +172 takes the first byte of the record the
// controller's +0x18 record points at, the clock is applied with the display's word +168 and the display steps. The
// timer then counts down; once it had run out it is set to 360, 0C25B78C is cleared and the step counted on.
void shootout_ready_step(ContextPointer context) {
    constexpr uint32_t kClearBallState = 0x0C0B59CC;    // match_clear_ball_state()
    constexpr uint32_t kApplyClock = 0x0C09311C;        // hud_display_apply_clock(display, value)
    constexpr uint32_t kDisplayStep = 0x0C093C18;       // hud_display_state_step(display)
    constexpr uint32_t kDisplayValue = 168, kDisplayCode = 172, kDisplayShown = 173;
    constexpr uint32_t kWord25B78C = 0x0C25B78C;
    constexpr int32_t kReadyFrame = 30, kNextTimer = 360;
    // Saved pr and a local.
    GuestFrame frame(8);
    if (load<int32_t>(match_state(context) + kStateTimer) == kReadyFrame) {
        call_game(kSetStateBytes, 1, 1, 1, 0);
        call_game(kClearBallState);
        if (load<int8_t>(load<uint32_t>(context.address + kContextDisplay) + kDisplayShown) == 0) {
            const uint32_t holder = load<uint32_t>(load<uint32_t>(context.address + kContextFlaggedState));
            store<int8_t>(load<uint32_t>(context.address + kContextDisplay) + kDisplayCode, load<int8_t>(holder));
            const uint32_t display = load<uint32_t>(context.address + kContextDisplay);
            call_game(kApplyClock, display, load<uint32_t>(display + kDisplayValue));
            call_game(kDisplayStep, load<uint32_t>(context.address + kContextDisplay));
        }
    }
    const uint32_t state = match_state(context);
    const int32_t timer = load<int32_t>(state + kStateTimer);
    store<int32_t>(state + kStateTimer, timer - 1);
    if (timer > 0) return;
    store<int32_t>(match_state(context) + kStateTimer, kNextTimer);
    store<uint32_t>(kWord25B78C, 0);
    const uint32_t step = match_state(context) + kStateStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
}

// pk_shootout_kick_step: step 4, the kick. The kicker is the match object at word +792 of the record the controller's
// +0x18 record points at (the holder); his halfword +68 picks a kind record of the controller's +0x38 table. Sets
// the state bytes to 1; while that kind record's byte +16 is 15 shows the minute marker (unless the holder's word
// +120 is set), otherwise clears the player card and the stat boxes. The step timer then runs down to -60 (at once
// to the end while it is not positive and the action state word is zero); at the end the kicker's slot record gets
// byte +23 = 2, its slot table is refreshed (kind 5) and the frame count 0C25B78C is counted up.
// Then the event of the kick (0C2E4720, with its timer 0C2E4724):
// * while one is pending its timer counts down; when it runs out the step is counted on, the step timer set to 60
//   (event 10) or 30, the three event words cleared and the play block's words +44/+48 set to the two sides'
//   team indices (bytes +9/+8 of the +0x18 record);
// * otherwise the ball is checked for leaving play. With a goal side set (world +14752 not -2): event 10 for one
//   frame with the play block's +176 the world's player +14512 - when the world's +14704 is set, its owner +14516
//   is not the kicking team and that player plays for the kicking team - or else the world's +14504, and +180 = 1
//   for team 0; then the team leaders are swapped, sub_0c0f49ea(record, 1), sound 102 and the pair owner's state
//   18. Without a goal side, when sub_0c0f1b24 answers non-zero: event 9 for one frame, sub_0c0f49ea(record, 0),
//   the play block's +176 the kicker and the owner state 19. Either way the result is settled
//   (pk_shootout_settle_result).
// Finally, once the frame count is beyond 120 the shootout gives up on the kick: the card and the stat boxes are
// cleared, event 9 is set with no timer, sub_0c0f49ea(record, 0), the play block's +176 the kicker, the owner
// state 19, and the result is settled (a tail call).
void shootout_kick_step(ContextPointer context) {
    constexpr uint32_t kDrawMinuteMarker = 0x0C0EA90C;  // hud_draw_minute_marker(team, frames)
    constexpr uint32_t kClearPlayerCard = 0x0C0EAA64;   // hud_clear_player_card()
    constexpr uint32_t kClearStatBoxes = 0x0C0EA7D4;    // hud_clear_stat_boxes()
    constexpr uint32_t kRefreshSlotTable = 0x0C0E7654;  // player_refresh_slot_table(slot, kind)
    constexpr uint32_t kBallOutOfPlay = 0x0C07321C;     // match_check_ball_out_of_play(world)
    constexpr uint32_t kSwapTeamLeader = 0x0C0AD224;    // match_swap_team_leader()
    constexpr uint32_t kKickOutcome = 0x0C0F49EA;       // player_commit_attempt(record, scored)
    constexpr uint32_t kKickTest = 0x0C0F1B24;          // player_ball_in_reach_or_wide() -> non-zero
    constexpr uint32_t kPlaySoundB = 0x0C116052;        // snd_play_se_b(effect)
    constexpr uint32_t kSettleResult = 0x0C0F5058;      // pk_shootout_settle_result(record)
    constexpr uint32_t kContextWorld = 0x04, kContextActionState = 0x10, kContextKindTable = 0x38;
    constexpr uint32_t kObjects = 196, kObjectKind = 68, kObjectSlotRecord = 3328, kObjectSide = 14;
    constexpr uint32_t kHolderKicker = 792, kHolderMarkerHidden = 120;
    constexpr uint32_t kKindByte = 16;
    constexpr uint8_t kKindRunUp = 15;
    constexpr uint32_t kFlaggedTeam = 8, kFlaggedOtherTeam = 9;
    constexpr uint32_t kSlotByte23 = 23;
    constexpr uint8_t kSlotByte23Value = 2;
    constexpr uint32_t kRefreshKind = 5;
    constexpr int32_t kTimerEnd = -60;
    constexpr uint32_t kFrameCount = 0x0C25B78C;        // s32
    constexpr int32_t kGiveUpFrames = 120;
    constexpr uint32_t kWorldGoalSide = 14752, kWorldPlayer = 14512, kWorldOwner = 14516, kWorldFlag = 14704;
    constexpr uint32_t kWorldFallback = 14504;
    constexpr int32_t kNone = -2;
    constexpr uint32_t kPlayFirst = 44, kPlaySecond = 48, kPlayPlayer = 176, kPlayTeamZero = 180;
    constexpr uint32_t kGoalEvent = 10, kMissEvent = 9;
    constexpr int32_t kGoalEventTimer = 60, kOtherEventTimer = 30;
    constexpr uint32_t kGoalOwnerState = 18, kMissOwnerState = 19;
    constexpr uint32_t kSound = 102;
    const auto flagged = [&] { return load<uint32_t>(context.address + kContextFlaggedState); };
    const auto play_block = [&] { return load<uint32_t>(context.address + kContextPlayBlock); };
    const auto world = [&] { return load<uint32_t>(context.address + kContextWorld); };
    const auto object = [&](uint32_t index) { return load<uint32_t>(context.address + kObjects + 4 * index); };
    const uint32_t holder = load<uint32_t>(flagged());
    const auto record_miss = [&](uint32_t eventFrames) {
        store<uint32_t>(kEvent, kMissEvent);
        store<uint32_t>(kEventTimer, eventFrames);
        call_game(kKickOutcome, flagged(), 0);
        store<uint32_t>(play_block() + kPlayPlayer, load<uint32_t>(holder + kHolderKicker));
        store<uint32_t>(load<uint32_t>(kPairOwner), kMissOwnerState);
    };
    {
        // Saved r8..r13, pr and a local (the kind record).
        GuestFrame frame(32);
        const int32_t kind = load<int16_t>(object(load<uint32_t>(holder + kHolderKicker)) + kObjectKind);
        const uint32_t kindRecord = load<uint32_t>(load<uint32_t>(context.address + kContextKindTable) + 4 * kind);
        call_game(kSetStateBytes, 1, 1, 1, 1);
        if (load<uint8_t>(kindRecord + kKindByte) == kKindRunUp) {
            if (load<uint32_t>(holder + kHolderMarkerHidden) == 0) {
                const int32_t team = load<int8_t>(flagged() + kFlaggedTeam);
                call_game(kDrawMinuteMarker, team, load<uint32_t>(match_state(context) + kStateTimer));
            }
        } else {
            call_game(kClearPlayerCard);
            call_game(kClearStatBoxes);
        }
        const uint32_t state = match_state(context);
        bool finished = true;
        if (load<int32_t>(state + kStateTimer) > 0 ||
            load<uint32_t>(load<uint32_t>(context.address + kContextActionState)) != 0) {
            const int32_t timer = load<int32_t>(state + kStateTimer);
            store<int32_t>(state + kStateTimer, timer - 1);
            finished = !(timer > kTimerEnd);
        }
        if (finished) {
            const uint32_t slot = load<uint32_t>(object(load<uint32_t>(holder + kHolderKicker)) + kObjectSlotRecord);
            store<uint8_t>(slot + kSlotByte23, kSlotByte23Value);
            call_game(kRefreshSlotTable, slot, kRefreshKind);
            store<int32_t>(kFrameCount, load<int32_t>(kFrameCount) + 1);
        }

        if (load<uint32_t>(kEvent) != 0) {
            const uint32_t eventTimer = load<uint32_t>(kEventTimer);
            store<uint32_t>(kEventTimer, eventTimer - 1);
            if (eventTimer == 0) {
                const uint32_t step = match_state(context) + kStateStep;
                store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
                const int32_t timer = load<uint32_t>(kEvent) == kGoalEvent ? kGoalEventTimer : kOtherEventTimer;
                store<int32_t>(match_state(context) + kStateTimer, timer);
                store<uint32_t>(kEvent, 0);
                store<uint32_t>(kEventTimer, 0);
                store<uint32_t>(kEventWord, 0);
                store<uint32_t>(play_block() + kPlayFirst, load<uint8_t>(flagged() + kFlaggedOtherTeam));
                store<uint32_t>(play_block() + kPlaySecond, load<uint8_t>(flagged() + kFlaggedTeam));
            }
        } else {
            call_game(kBallOutOfPlay, world());
            if (load<int32_t>(world() + kWorldGoalSide) != kNone) {
                const uint32_t team = load<uint8_t>(flagged() + kFlaggedTeam);
                const uint32_t teamZero = team == 0 ? 1 : 0;
                const uint32_t ball = world();
                uint32_t player;
                if (load<int32_t>(ball + kWorldFlag) != kNone && load<uint32_t>(ball + kWorldOwner) != team &&
                    static_cast<uint32_t>(static_cast<int32_t>(
                        load<int8_t>(object(load<uint32_t>(ball + kWorldPlayer)) + kObjectSide))) == team) {
                    player = load<uint32_t>(world() + kWorldPlayer);
                } else {
                    player = load<uint32_t>(world() + kWorldFallback);
                }
                store<uint32_t>(play_block() + kPlayPlayer, player);
                store<uint32_t>(play_block() + kPlayTeamZero, teamZero);
                store<uint32_t>(kEvent, kGoalEvent);
                store<uint32_t>(kEventTimer, 1);
                call_game(kSwapTeamLeader);
                call_game(kKickOutcome, flagged(), 1);
                call_game(kPlaySoundB, kSound);
                store<uint32_t>(load<uint32_t>(kPairOwner), kGoalOwnerState);
            } else if (call_game<uint32_t>(kKickTest, flagged()) != 0) {
                record_miss(1);
            }
            call_game(kSettleResult, flagged());
        }
        if (load<int32_t>(kFrameCount) <= kGiveUpFrames) return;
        call_game(kClearPlayerCard);
        call_game(kClearStatBoxes);
        record_miss(0);
    }
    tail_call_game(kSettleResult, flagged());
}

// pk_shootout_after_kick_step (pk_shootout_after_kick a few bytes in): step 5, after a kick. Checks the match counter,
// then counts the step timer down. While it runs, and a goal side is set (world +14752 not -2), the marks are refreshed
// for the timer and the frame count 0C29E154 is counted up. When it had run out: the banner frame is drawn, the kick is
// recorded (pk_shootout_record_kick answers how many steps to move on), outside match mode 3 the state block is
// re-initialised and 0C2DCEBC set to 1; then, with a goal side set, the goal record is built for the replay (a tail
// call) - except at step 6 when the match record's byte +11 is not 4, the state's +8 is zero, the record's mode
// (+8) is not 1 and the controller's +0x18 record has byte +125 = 0, or 2 with the current side 0, or 1 with the
// current side 1.
void shootout_after_kick_step(ContextPointer context) {
    constexpr uint32_t kCounterCheck = 0x0C0BB2B8;      // match_counter_reset_check()
    constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
    constexpr uint32_t kRecordKick = 0x0C0F4E38;        // pk_shootout_record_kick(record) -> steps to advance
    constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;    // match_init_state_block()
    constexpr uint32_t kBuildGoalRecord = 0x0C0CE7A8;   // replay_build_goal_record()
    constexpr uint32_t kUpdateDisplay = 0x0C0F4DC8;     // pk_shootout_update_display(record, frames)
    constexpr uint32_t kContextWorld = 0x04;
    constexpr uint32_t kWorldGoalSide = 14752;          // world: s32 goal side, -2 for none
    constexpr int32_t kNoSide = -2;
    constexpr uint32_t kStateMode = 0x04, kStateKind = 0x08;    // match state: s16
    constexpr int16_t kMainMode = 3;
    constexpr uint32_t kStateBlockFlag = 0x0C2DCEBC;    // u32
    constexpr uint32_t kFrameCount = 0x0C29E154;        // u32
    constexpr int16_t kLastKickStep = 6;
    constexpr uint32_t kRecordMode = 8, kRecordCurrent = 10, kRecordByte11 = 11;
    constexpr uint8_t kByte11Skip = 4, kModeSkip = 1;
    constexpr uint32_t kFlaggedByte125 = 125;
    const auto goal_side_set = [&] {
        return load<int32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldGoalSide) != kNoSide;
    };
    {
        // Saved r8, r13, pr and a local.
        GuestFrame frame(16);
        call_game(kCounterCheck);
        const uint32_t state = match_state(context);
        const int32_t timer = load<int32_t>(state + kStateTimer);
        store<int32_t>(state + kStateTimer, timer - 1);
        if (timer != 0) {
            if (!goal_side_set()) return;
            call_game(kUpdateDisplay, load<uint32_t>(context.address + kContextFlaggedState),
                      load<uint32_t>(match_state(context) + kStateTimer));
            store<uint32_t>(kFrameCount, load<uint32_t>(kFrameCount) + 1);
            return;
        }
        call_game(kDrawBannerFrame);
        const uint32_t step = match_state(context) + kStateStep;
        const int32_t advance = call_game<int32_t>(kRecordKick, load<uint32_t>(context.address + kContextFlaggedState));
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + advance));
        if (load<int16_t>(match_state(context) + kStateMode) != kMainMode) {
            call_game(kInitStateBlock);
            store<uint32_t>(kStateBlockFlag, 1);
        }
        if (!goal_side_set()) return;
        if (load<int16_t>(match_state(context) + kStateStep) == kLastKickStep) {
            const uint32_t record = load<uint32_t>(context.address + kContextMatchRecord);
            if (load<uint8_t>(record + kRecordByte11) != kByte11Skip &&
                load<int16_t>(match_state(context) + kStateKind) == 0 &&
                load<uint8_t>(record + kRecordMode) != kModeSkip) {
                const uint32_t currentRecord = load<uint32_t>(context.address + kContextMatchRecord);
                const uint32_t flaggedRecord = load<uint32_t>(context.address + kContextFlaggedState);
                const int32_t current = load<int8_t>(currentRecord + kRecordCurrent);
                const uint8_t flagged = load<uint8_t>(flaggedRecord + kFlaggedByte125);
                if (flagged == 0 || (current == 0 && flagged == 2) || (current == 1 && flagged == 1)) return;
            }
        }
    }
    tail_call_game(kBuildGoalRecord);
}

// pk_shootout_report_result: hands the shootout's result (byte +125 of the controller's +0x18 record: 1 or 2 for the
// side that won, presumably) to the competition record of the match mode - sub_0c083708 with the session record in mode
// 3, sub_0c087fa0 with the knockout record in modes 2 and 12 - and notes it in 0C25B785 (0 for 1, 1 for 2). When the
// state's word +84 is 1 the result is first mapped 1 -> 2 and then 2 -> 1, one after the other as the original
// does (so a 1 stays 1 and a 2 becomes 1). sub_0c087fa0 can also read the fourth argument register (through
// competition_read_slot_pairs, for a round byte outside 0..4), which the original passes on unchanged from its caller; it is left
// untouched here too.
void report_shootout_result(ContextPointer context) {
    constexpr uint32_t kSessionResult = 0x0C083708;     // sub_0c083708(record, result)
    constexpr uint32_t kKnockoutResult = 0x0C087FA0;    // sub_0c087fa0(record, result)
    constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
    constexpr uint32_t kKnockoutRecordPointer = 0x0C2DB094;
    constexpr uint32_t kResultNote = 0x0C25B785;        // u8
    constexpr uint32_t kFlaggedResult = 125;
    constexpr uint32_t kStateKind = 0x08;               // match state: s16 match mode
    constexpr int16_t kSessionMode = 3, kKnockoutMode = 2, kKnockoutMode12 = 12;
    constexpr int32_t kSwapped = 1;
    // Saved r13 and pr.
    GuestFrame frame(8);
    int32_t result = load<int8_t>(load<uint32_t>(context.address + kContextFlaggedState) + kFlaggedResult);
    if (load<int32_t>(match_state(context) + kStateWord84) == kSwapped) {
        if (static_cast<uint8_t>(result) == 1) result = 2;
        if (static_cast<uint8_t>(result) == 2) result = 1;
    }
    const int16_t mode = load<int16_t>(match_state(context) + kStateKind);
    if (mode == kSessionMode) {
        call_game(kSessionResult, load<uint32_t>(kSessionRecordPointer), result);
    } else if (mode == kKnockoutMode || mode == kKnockoutMode12) {
        call_game(kKnockoutResult, load<uint32_t>(kKnockoutRecordPointer), result);
    }
    if (static_cast<uint8_t>(result) == 1) store<uint8_t>(kResultNote, 0);
    if (static_cast<uint8_t>(result) == 2) store<uint8_t>(kResultNote, 1);
}

// pk_shootout_update_display @0C0F4DC8: every 20 frames of `frames` redraws the kick marks of the shootout record
// (team byte +8, the two sides' marks +124 and +123) and then the banner frame; 10 frames later redraws them with
// the second side's marks cleared and then shows the goal text (both as tail calls).
void pk_shootout_update_display(uint32_t record, int32_t frames) {
    constexpr uint32_t kDrawMarks = 0x0C0F4C46;         // pk_shootout_draw_marks(team, first, second)
    constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
    constexpr uint32_t kShowGoalText = 0x0C0E9CB4;      // hud_show_goal_text()
    constexpr uint32_t kRecordTeam = 8, kFirstMarks = 124, kSecondMarks = 123;
    constexpr int32_t kPeriod = 20, kHalfPeriod = 10;
    uint32_t next;
    {
        GuestFrame frame(8);    // saved r13 and pr
        const int32_t phase = game_mod(frames, kPeriod);
        const int32_t team = load<int8_t>(record + kRecordTeam);
        if (phase == 0) {
            call_game(kDrawMarks, team, static_cast<int32_t>(load<int8_t>(record + kFirstMarks)),
                      static_cast<int32_t>(load<int8_t>(record + kSecondMarks)));
            next = kDrawBannerFrame;
        } else if (phase == kHalfPeriod) {
            call_game(kDrawMarks, team, static_cast<int32_t>(load<int8_t>(record + kFirstMarks)), 0);
            next = kShowGoalText;
        } else {
            return;
        }
    }
    tail_call_game(next);
}

// pk_shootout_draw_marks @0C0F4C46: the kick marks of one side on sprite layer 3. The number of kicks per side
// comes from 0C16DC48 by the match mode's setting A (3, 4 or 5; 12345 for the open-ended shootout, drawn as 5);
// the marks are each as wide as sprite 3125's layout entry and centred on the 56-unit row from x = 24, mark `index`
// being cleared (sprite_layer_free_in_rect over its cell) and redrawn as sprite 19509 (`mark` 1), 19506 (2), 19511
// (3) or 19512 (anything else). The rows sit `team` times sprite 1098's height below the screen word at 0C362304
// plus 12. For the open-ended shootout the first team's row also gets sprite 19505 left of the marks (by sprite
// 3121's width, one height higher). MACL is saved and restored around the products, as the original does.
void pk_shootout_draw_marks(uint32_t team, uint32_t index, uint32_t mark) {
    constexpr uint32_t kModeSettingA = 0x0C1130EE;      // match_mode_setting_a() -> u8
    constexpr uint32_t kScreenWord = 0x0C122514;        // engine_word_0c362304_get()
    constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame)
    constexpr uint32_t kFreeInRect = 0x0C122D4E;        // sprite_layer_free_in_rect(layer, x0, y0, x1, [stack] y1)
    constexpr uint32_t kKicksPerSide = 0x0C16DC48;      // s32 per setting
    constexpr uint32_t kLayout = 0x0C1A2A98;            // 6 bytes per sprite frame: +4 width, +5 height
    constexpr uint32_t kMarkEntry = kLayout + 18750;    // sprite 3125
    constexpr uint32_t kLabelEntry = kLayout + 18726;   // sprite 3121
    constexpr uint32_t kRowHeight = kLayout + 6593;     // sprite 1098's height byte
    constexpr uint32_t kWidth = 4, kHeight = 5;
    constexpr int32_t kOpenEnded = 12345, kOpenEndedKicks = 5;
    constexpr int32_t kRowWidth = 56, kLeft = 24, kTopOffset = 12;
    constexpr uint32_t kLayer = 3;
    constexpr uint32_t kLabelSprite = 19505;
    constexpr uint32_t kScoredSprite = 19509, kMissedSprite = 19506, kMark3Sprite = 19511, kOtherSprite = 19512;
    const SavedMacl savedMacl;
    // Saved r8..r13, pr, MACL and 12 bytes of locals.
    GuestFrame frame(44);
    const uint8_t teamByte = static_cast<uint8_t>(team);
    const uint8_t markByte = static_cast<uint8_t>(mark);
    const int32_t kicks = load<int32_t>(kKicksPerSide + 4 * (call_game<uint32_t>(kModeSettingA) & 0xFF));
    const int32_t shown = kicks == kOpenEnded ? kOpenEndedKicks : kicks;
    const uint32_t markWidth = load<uint8_t>(kMarkEntry + kWidth);
    uint32_t rowWidth;
    if (shown == 3) {
        rowWidth = 3 * markWidth;
    } else if (shown == 4) {
        rowWidth = 4 * markWidth;
    } else {
        rowWidth = 5 * markWidth;
    }
    const int32_t offset = static_cast<int32_t>(multiply_32(markWidth, index & 0xFF));
    const int32_t x = (kRowWidth - static_cast<int32_t>(rowWidth)) / 2 + offset + kLeft;
    const uint32_t rows = multiply_u16(teamByte, load<uint8_t>(kRowHeight));
    const int32_t y = static_cast<int32_t>(rows + call_game<uint32_t>(kScreenWord)) + kTopOffset;
    if (kicks == kOpenEnded && teamByte == 0) {
        const int32_t fullRow = static_cast<int32_t>(5 * load<uint8_t>(kMarkEntry + kWidth));
        const int32_t labelX = (kRowWidth - fullRow) / 2 + fullRow -
                               static_cast<int32_t>(load<uint8_t>(kLabelEntry + kWidth)) + kLeft;
        const uint32_t raise = 0u - load<uint8_t>(kLabelEntry + kHeight);
        uint32_t labelY;
        {
            PushedWords savedRaise{raise};
            labelY = call_game<uint32_t>(kScreenWord) + raise + kTopOffset;
        }
        call_game(kSpriteAlloc, kLayer, labelX, labelY, kLabelSprite);
    }
    {
        PushedWords bottom{static_cast<uint32_t>(y) + load<uint8_t>(kMarkEntry + kHeight)};
        call_game(kFreeInRect, kLayer, x, y, x + static_cast<int32_t>(load<uint8_t>(kMarkEntry + kWidth)));
    }
    uint32_t sprite;
    switch (markByte) {
    case 1: sprite = kScoredSprite; break;
    case 2: sprite = kMissedSprite; break;
    case 3: sprite = kMark3Sprite; break;
    default: sprite = kOtherSprite; break;
    }
    call_game(kSpriteAlloc, kLayer, x, y, sprite);
}

// pk_shootout_record_kick @0C0F4E38: records the kick just taken by the shootout record's team (byte +8) and
// decides how the shootout goes on. Its result is added to the step: -3 to take the next kick, 1 when the
// shootout is over (the step timer is then set to 100). The record keeps per side (0/1): a limit (+119), a kick
// counter (+121), a flag (+126, negative once that side is decided) and five marks from +128 (5 bytes a side); the
// kick index (+124) and the mark of the last kick (+123).
//   * The mark goes to the team's marks at the kick index, the marks are redrawn and the banner frame drawn.
//   * The shootout is over when a side's flag is negative or, with a fixed number of kicks per side (0C16DC48 by
//     the match mode's setting A), when the second team (1) has taken its last kick. In the open-ended shootout
//     (12345, five marks shown) the second team's fifth kick instead moves both rows on: each side's counter wraps
//     to 0 at its limit minus 1 (or counts up), its flag is set to 1, its marks move one place left and are
//     redrawn with the last one cleared.
//   * Otherwise, after the second team's kick, the kick index and both counters count up.
//   * When the shootout is over all marks are redrawn, a zero mark as 3.
int32_t pk_shootout_record_kick(uint32_t record, ContextPointer context) {
    constexpr uint32_t kModeSettingA = 0x0C1130EE;      // match_mode_setting_a() -> u8
    constexpr uint32_t kDrawMarks = 0x0C0F4C46;         // pk_shootout_draw_marks(team, index, mark)
    constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
    constexpr uint32_t kKicksPerSide = 0x0C16DC48;      // s32 per setting
    constexpr int32_t kOpenEnded = 12345, kOpenEndedKicks = 5;
    constexpr uint32_t kTeam = 8, kLimits = 119, kCounters = 121, kMark = 123, kKickIndex = 124, kDecided = 126;
    constexpr uint32_t kMarks = 128, kMarksPerSide = 5;
    constexpr uint8_t kSecondTeam = 1;
    constexpr int8_t kDrawnZeroMark = 3;
    constexpr int32_t kStepsToNextKick = -3, kStepsWhenOver = 1;
    constexpr int32_t kOverTimer = 100;
    constexpr int32_t kSides = 2;
    enum class Outcome { kNextKick, kRotate, kOver };
    const auto add_byte = [](uint32_t address, int8_t amount) {
        store<int8_t>(address, static_cast<int8_t>(load<int8_t>(address) + amount));
    };
    const auto side_marks = [&](uint32_t side) { return record + kMarks + kMarksPerSide * side; };
    // Saved r8..r13, pr and two locals.
    GuestFrame frame(36);
    const int32_t kicksSetting = load<int32_t>(kKicksPerSide + 4 * (call_game<uint32_t>(kModeSettingA) & 0xFF));
    const int32_t kicks = kicksSetting == kOpenEnded ? kOpenEndedKicks : kicksSetting;

    const uint32_t team = load<uint8_t>(record + kTeam);
    store<int8_t>(side_marks(team) + load<uint8_t>(record + kKickIndex), load<int8_t>(record + kMark));
    call_game(kDrawMarks, static_cast<int32_t>(load<int8_t>(record + kTeam)),
              static_cast<int32_t>(load<int8_t>(record + kKickIndex)),
              static_cast<int32_t>(load<int8_t>(record + kMark)));
    call_game(kDrawBannerFrame);

    const auto last_kick = [&] {
        return static_cast<uint32_t>(load<uint8_t>(record + kKickIndex)) == static_cast<uint32_t>(kicks - 1);
    };
    const bool decided = load<int8_t>(record + kDecided) < 0;
    Outcome outcome;
    if (kicksSetting != kOpenEnded) {
        if (decided || load<int8_t>(record + kDecided + 1) < 0) {
            outcome = Outcome::kOver;
        } else if (load<uint8_t>(record + kTeam) == kSecondTeam && last_kick()) {
            outcome = Outcome::kOver;
        } else {
            outcome = Outcome::kNextKick;
        }
    } else if (decided || load<int8_t>(record + kDecided + 1) < 0) {
        outcome = Outcome::kOver;
    } else {
        outcome = last_kick() ? Outcome::kRotate : Outcome::kNextKick;
    }

    switch (outcome) {
    case Outcome::kNextKick:
        if (load<uint8_t>(record + kTeam) == kSecondTeam) {
            add_byte(record + kKickIndex, 1);
            add_byte(record + kCounters, 1);
            add_byte(record + kCounters + 1, 1);
        }
        return kStepsToNextKick;
    case Outcome::kRotate:
        if (load<uint8_t>(record + kTeam) != kSecondTeam) return kStepsToNextKick;
        for (uint32_t side = 0; side < static_cast<uint32_t>(kSides); ++side) {
            const uint32_t counter = record + kCounters + side;
            const uint32_t wrapAt = static_cast<uint32_t>(load<int8_t>(record + kLimits + side) - 1);
            if (static_cast<uint32_t>(load<uint8_t>(counter)) == wrapAt) {
                store<int8_t>(counter, 0);
            } else {
                add_byte(counter, 1);
            }
            store<int8_t>(record + kDecided + side, 1);
            const uint32_t marks = side_marks(side);
            for (uint32_t index = 1; index < kMarksPerSide; ++index) {
                store<int8_t>(marks + index - 1, load<int8_t>(marks + index));
            }
            for (uint32_t index = 0; index + 1 < kMarksPerSide; ++index) {
                call_game(kDrawMarks, side, index, static_cast<int32_t>(load<int8_t>(side_marks(side) + index)));
            }
            call_game(kDrawMarks, side, kMarksPerSide - 1, 0);
        }
        return kStepsToNextKick;
    case Outcome::kOver:
        for (uint32_t side = 0; side < static_cast<uint32_t>(kSides); ++side) {
            for (int32_t index = 0; index < kicks; ++index) {
                const uint32_t mark = side_marks(side) + static_cast<uint32_t>(index);
                if (load<uint8_t>(mark) != 0) {
                    store<int8_t>(record + kMark, load<int8_t>(mark));
                } else {
                    store<int8_t>(record + kMark, kDrawnZeroMark);
                }
                call_game(kDrawMarks, side, index, static_cast<int32_t>(load<int8_t>(record + kMark)));
            }
        }
        store<int32_t>(MatchContext(context).match_state() + kStateTimer, kOverTimer);
        return kStepsWhenOver;
    }
    return kStepsToNextKick;
}

// pk_shootout_settle_result: settles the shootout's result in the record's byte +125 and the flag word 0C2E677C. While
// neither side is decided (flags +126/+127 not negative) and, with a fixed number of kicks, not both flags are zero,
// the result is 3 (open) and the flag 0. Otherwise the two totals (s32 +140, +144) give 0 (level), 1 (first side ahead)
// or 2 (second side ahead), and the flag is set to 1 when the winning side's slot in the match record (byte +24 of
// slot 0 or 1) is in use and the record's team (+8) is the other side, or is free and the team is the winner.
void pk_shootout_settle_result(uint32_t record, ContextPointer context) {
    constexpr uint32_t kModeSettingA = 0x0C1130EE;      // match_mode_setting_a() -> u8
    constexpr uint32_t kKicksPerSide = 0x0C16DC48;      // s32 per setting
    constexpr int32_t kOpenEnded = 12345;
    constexpr uint32_t kResultFlag = 0x0C2E677C;        // u32
    constexpr uint32_t kTeam = 8, kResult = 125, kDecided = 126, kTotals = 140;
    constexpr uint32_t kFirstSlotInUse = 60, kSecondSlotInUse = 96;   // match record: slot 0 / 1 byte +24
    constexpr int8_t kLevel = 0, kFirstAhead = 1, kSecondAhead = 2, kOpen = 3;
    // Saved r11..r13 and pr.
    GuestFrame frame(16);
    const int32_t kicks = load<int32_t>(kKicksPerSide + 4 * (call_game<uint32_t>(kModeSettingA) & 0xFF));
    const int8_t firstDecided = load<int8_t>(record + kDecided);
    bool settle = firstDecided < 0 || load<int8_t>(record + kDecided + 1) < 0;
    if (!settle) settle = kicks != kOpenEnded && firstDecided == 0 && load<int8_t>(record + kDecided + 1) == 0;
    if (!settle) {
        store<uint32_t>(kResultFlag, 0);
        store<int8_t>(record + kResult, kOpen);
        return;
    }
    // The totals are read again for each comparison.
    const auto first_total = [&] { return load<int32_t>(record + kTotals); };
    const auto second_total = [&] { return load<int32_t>(record + kTotals + 4); };
    if (first_total() == second_total()) {
        store<int8_t>(record + kResult, kLevel);
    } else if (first_total() > second_total()) {
        store<int8_t>(record + kResult, kFirstAhead);
    } else if (!(first_total() >= second_total())) {
        store<int8_t>(record + kResult, kSecondAhead);
    }
    const auto result = [&] { return load<uint8_t>(record + kResult); };
    const auto slot_in_use = [&](uint32_t offset) {
        return load<int8_t>(load<uint32_t>(context.address + 0x0C) + offset) != 0;
    };
    if (result() == kFirstAhead && load<uint8_t>(record + kTeam) == 1 && slot_in_use(kFirstSlotInUse)) {
        store<uint32_t>(kResultFlag, 1);
    } else if (result() == kSecondAhead && load<int8_t>(record + kTeam) == 0 && slot_in_use(kSecondSlotInUse)) {
        store<uint32_t>(kResultFlag, 1);
    }
    if (result() == kFirstAhead && load<int8_t>(record + kTeam) == 0 && !slot_in_use(kFirstSlotInUse)) {
        store<uint32_t>(kResultFlag, 1);
    } else if (result() == kSecondAhead && load<uint8_t>(record + kTeam) == 1 && !slot_in_use(kSecondSlotInUse)) {
        store<uint32_t>(kResultFlag, 1);
    }
}

// pk_shootout_pick_kicker: picks the player who takes the next kick for the side of `record` (byte +8) and stores his
// object index in the side's team record (+792). In the shootout (the match state's halfword +0x10 not 8) he comes from
// the side's kicking order (11 signed bytes from +97) at the side's kick counter (+121). In phase 8 the team record's
// own list (object indices from +4) is used: its first entry when the match record's byte +35 names the side; its
// eleventh when the side's slot state is 37 and the side's word at 0C2C023C is 1; otherwise the entry the table at
// 0C16E666 gives for the slot state. When that player's slot record (+3328) has byte +15 = 1, the eleven entries of
// the state's preference row (0C16E4C4, 11 bytes per state) are tried in turn and the first player whose byte +15 is
// zero is taken (the last one tried when none is). The original saves and restores MACL around its products; no
// product is left in it here, which is the same on exit.
void pk_shootout_pick_kicker(uint32_t record, ContextPointer context) {
    constexpr uint32_t kTeams = 76, kObjects = 196, kObjectSlotRecord = 3328, kSlotUnavailable = 15;
    constexpr uint32_t kTeamPlayers = 4, kTeamKicker = 792;
    constexpr uint32_t kSide = 8, kKickingOrder = 97, kCounters = 121;
    constexpr uint32_t kRecordOwnSide = 35, kSlots = 36, kSlotSize = 36, kSlotState = 8;
    constexpr uint32_t kStatePhase = 0x10;
    constexpr int16_t kSetPiecePhase = 8;
    constexpr int8_t kStateWithAlternate = 37;
    constexpr uint32_t kAlternateWords = 0x0C2C023C;      // u32 per side
    constexpr uint32_t kAlternateEntry = 44;              // team record: the eleventh object index
    constexpr uint32_t kEntryForState = 0x0C16E666;       // u8 list entry per slot state
    constexpr uint32_t kPreferenceRows = 0x0C16E4C4;      // 11 u8 list entries per slot state
    constexpr int32_t kPlayersPerTeam = 11;
    const uint32_t side = load<uint8_t>(record + kSide);
    const uint32_t team = load<uint32_t>(context.address + kTeams + 4 * side);
    const auto match_record = [&] { return load<uint32_t>(context.address + 0x0C); };
    const auto slot_state = [&] { return load<int8_t>(match_record() + kSlots + kSlotSize * side + kSlotState); };
    const auto list_entry = [&](uint32_t entry) { return load<uint32_t>(team + kTeamPlayers + 4 * entry); };
    const auto unavailable = [&](uint32_t object) {
        const uint32_t slotRecord = load<uint32_t>(load<uint32_t>(context.address + kObjects + 4 * object) +
                                                   kObjectSlotRecord);
        return load<int8_t>(slotRecord + kSlotUnavailable);
    };
    uint32_t kicker;
    if (load<int16_t>(MatchContext(context).match_state() + kStatePhase) != kSetPiecePhase) {
        const uint32_t counter = load<uint8_t>(record + kCounters + side);
        kicker = static_cast<uint32_t>(static_cast<int32_t>(
            load<int8_t>(record + kKickingOrder + static_cast<uint32_t>(kPlayersPerTeam) * side + counter)));
    } else {
        if (load<uint8_t>(match_record() + kRecordOwnSide) == side) {
            kicker = list_entry(0);
        } else if (slot_state() == kStateWithAlternate && load<uint32_t>(kAlternateWords + 4 * side) == 1) {
            kicker = load<uint32_t>(team + kAlternateEntry);
        } else {
            kicker = list_entry(load<uint8_t>(kEntryForState + static_cast<uint32_t>(slot_state())));
        }
        if (unavailable(kicker) == 1) {
            for (int32_t choice = 0; choice < kPlayersPerTeam; ++choice) {
                const int32_t row = kPlayersPerTeam * static_cast<int16_t>(slot_state());
                kicker = list_entry(load<uint8_t>(kPreferenceRows + static_cast<uint32_t>(row) +
                                                  static_cast<uint32_t>(choice)));
                if (unavailable(kicker) == 0) break;
            }
        }
    }
    store<uint32_t>(team + kTeamKicker, kicker);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C6208, pk_shootout_intro_step, game::match::shootout_intro_step)
VS2_GAME_FUNCTION(0x0C0C62FA, pk_shootout_setup_step, game::match::shootout_setup_step)
VS2_GAME_FUNCTION(0x0C0C6372, pk_shootout_restart_step, game::match::shootout_restart_step)
VS2_GAME_FUNCTION(0x0C0C6408, pk_shootout_ready_step, game::match::shootout_ready_step)
VS2_GAME_FUNCTION(0x0C0C6704, pk_shootout_after_kick_step, game::match::shootout_after_kick_step)
VS2_GAME_FUNCTION(0x0C0C67FC, pk_shootout_report_result, game::match::report_shootout_result)
VS2_GAME_FUNCTION(0x0C0F4DC8, pk_shootout_update_display, game::match::pk_shootout_update_display)
VS2_GAME_FUNCTION(0x0C0F4C46, pk_shootout_draw_marks, game::match::pk_shootout_draw_marks)
VS2_GAME_FUNCTION(0x0C0F4E38, pk_shootout_record_kick, game::match::pk_shootout_record_kick)
VS2_GAME_FUNCTION(0x0C0F5058, pk_shootout_settle_result, game::match::pk_shootout_settle_result)
VS2_GAME_FUNCTION(0x0C0F168A, pk_shootout_pick_kicker, game::match::pk_shootout_pick_kicker)
VS2_GAME_FUNCTION(0x0C0C6478, pk_shootout_kick_step, game::match::shootout_kick_step)
