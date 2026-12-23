// Steps of the handler window at 0C13A264 (run by match_mode_jump_time_up, see match_calls.cpp), the end of the playing
// time. Each step works on the match state (the controller's +0x34 record): its s16 +0x14 is the step, its s32 +0x20
// the step timer, its s16 +0x08 the match mode (6 skips the sounds and banners).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/ai/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {

// match_time_up_step: the moment the time is up. Sets the four state bytes to 1 and (outside mode 6) plays command 8
// and sound 308 and draws the team header; sets up the match statistics of the record's row (+11). With the scores
// level the step timer becomes 380 with a match mode set, otherwise 290 (190 when the mode's setting A is set),
// copied to 0C2E4730 in state +0x12 = 9 when setting A is clear; then the "time up" banner (outside mode 6) and
// player_enter_state_12 on the controller's +0x1C record. With a winner the timer becomes 380 or 190; in record mode 2
// (+9) 0C0B9DEA, the match info, side count, team scores, 0C0C8550 and the ball state reset follow,
// otherwise the "time up" banner; then the sound queues are reset and, when the winning side's slot is in use
// (byte +24), the queue gets bytes for that side. Finally the replay rate (0C29E120) is set to 256, the pair
// select step runs and the step is counted on.
void time_up_step(ContextPointer context) {
    constexpr uint32_t kReplayRate = 0x0C29E120;  // s32 in 1/256 frames
    constexpr uint32_t kLevelTimerCopy = 0x0C2E4730;  // u32
    constexpr uint32_t kStateMode = 0x08, kStateSubPhase = 0x12, kStateStep = 0x14, kStateTimer = 0x20;
    constexpr int16_t kQuietMode = 6, kCopyTimerSubPhase = 9;
    constexpr uint32_t kRecordMode = 9, kRecordRow = 11, kSlotInUse = 24;
    constexpr uint8_t kRecordModeTwo = 2;
    constexpr uint32_t kContextPairRecord = 0x08, kContextMotionRecord = 0x1C;
    constexpr uint32_t kSound = 308;
    constexpr int32_t kModeTimer = 380, kLevelTimer = 290, kShortTimer = 190;
    constexpr uint32_t kReplayRateNormal = 256;
    constexpr int32_t kQueueBase = -119;
    const auto state = [&] { return MatchContext(context).match_state(); };
    const auto mode = [&] { return load<int16_t>(state() + kStateMode); };
    const auto set_timer = [&](int32_t withMode, int32_t without) {
        if (mode() != 0) {
            store<int32_t>(state() + kStateTimer, withMode);
        } else {
            store<int32_t>(state() + kStateTimer, without);
        }
    };
    const auto score = [&](uint32_t side) {
        return static_cast<uint32_t>(
            static_cast<int32_t>(load<int8_t>(MatchRecord(context).slot_at(side) + SlotRecord::kCounter)));
    };
    {
        // Saved r13, pr and two locals.
        GuestFrame frame(16);
        call::match_set_state_bytes(1, 1, 1, 1);
        if (mode() != kQuietMode) {
            call::snd_cue_cmd_8();
            call::snd_play_se_command_2(kSound);
            if (mode() != kQuietMode) call::hud_draw_team_header();
        }
        call::team_init_match_stats(load<uint8_t>(MatchRecord(context).address() + kRecordRow));
        if (score(0) == score(1)) {
            if ((static_cast<uint32_t>(call::match_mode_setting_column3()) & 0xFF) == 0) {
                set_timer(kModeTimer, kLevelTimer);
                if (load<int16_t>(state() + kStateSubPhase) == kCopyTimerSubPhase) {
                    store<int32_t>(kLevelTimerCopy, load<int32_t>(state() + kStateTimer));
                }
            } else {
                set_timer(kModeTimer, kShortTimer);
            }
            if (mode() != kQuietMode) call::hud_show_time_up();
            call::player_enter_state_12(load<uint32_t>(context.address + kContextMotionRecord));
        } else {
            set_timer(kModeTimer, kShortTimer);
            if (load<uint8_t>(MatchRecord(context).address() + kRecordMode) == kRecordModeTwo) {
                call::player_reset_state_step(load<uint32_t>(context.address + kContextMotionRecord));
                call::hud_draw_match_info();
                call::hud_draw_side_count();
                call::hud_draw_team_scores();
                call::match_player_reset_and_event_setup();
                call::match_clear_ball_state();
            } else {
                call::hud_show_time_up();
            }
            call::snd_queues_reset();
            // The winner by the unsigned comparison of the sign-extended scores, as the original does.
            const uint32_t winner = score(0) > score(1) ? 0 : 1;
            if (load<int8_t>(MatchRecord(context).slot_at(winner) + kSlotInUse) != 0) {
                const uint32_t flag = ~(static_cast<uint32_t>(kQueueBase) | (winner << 4));
                call::snd_queue_push_bytes(winner, 1, flag);
            }
        }
        store<uint32_t>(kReplayRate, kReplayRateNormal);
        call::ai_pair_select_step(load<uint32_t>(context.address + kContextPairRecord));
    }
    const uint32_t step = state() + kStateStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C59F2, match_time_up_step, game::match::time_up_step)
