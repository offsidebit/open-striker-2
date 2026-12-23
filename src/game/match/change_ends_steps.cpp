// Steps of the change of ends between periods: the sides are switched when asked for, the panels cleared, the
// period's message shown and the crowd and the music of the next period started.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/zones/functions.h"
#include "sh4ctx.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPanelSlotsHook = 0x0C116BE4;      // hud_panel_slots_hook_noop(56, 6, 60, 30, [stack] 0)
constexpr uint32_t kClearLayerFlagsThunk = 0x0C0E9070;  // sprite_layer_clear_flags_all_thunk()

constexpr uint32_t kSideToggle = 0x0C25B780;          // word: switch sides as well
constexpr uint32_t kResumePanel = 0x0C2E4974;         // word
constexpr uint32_t kStatsBytes = 0x0C2E674C;          // three u8
constexpr uint32_t kSavedTimer = 0x0C2E4730;          // word
constexpr uint32_t kSwitchOption = 0x0C25B77C;        // word: the option that switches the ends
constexpr uint32_t kPendingWord = 0x0C2855CC;         // word: 1 = the second voice set
constexpr uint32_t kFadeTimer = 0x0C2E1F88;           // word
constexpr uint32_t kHalfTimeFrames = 0x0C29DD20;      // word, counted up to 1000
constexpr uint32_t kCurrentSide = 0x0C25B785;         // s8
constexpr uint32_t kSelectedSide = 0x0C2E46FC;        // word: the side the player controls, -2 = both
constexpr uint32_t kTeamVoices = 0x0C1A00F4;          // u32 sound per team
constexpr uint32_t kResetAnimations = 0x0C139FF4;     // u32 animations: three standing, then three at +12
constexpr uint32_t kStatePhaseData = 48, kStateSettingWord = 52, kStateSettingValue = 56;
constexpr uint32_t kStateMode = 8;
constexpr uint32_t kContextTeams = 76, kContextTeamB = 80, kContextPlayers = 196;
constexpr uint32_t kContextWorld = 4, kContextGoalRecord = 28, kContextDisplay = 36;
constexpr uint32_t kContextPads = 60, kContextHeld = 68;
constexpr uint32_t kTeamUserControlled = 120;         // word of a team record

constexpr uint32_t kStatePreviousPhase = 18, kStateStep = 20, kStateTimer = 32, kStateSwitchRequest = 84;
constexpr uint32_t kContextOptions = 24;              // word of the match context: record with a s8 flag at +125
constexpr uint32_t kOptionsStatsPanel = 125;
constexpr uint32_t kCrowdChannel = 11, kCrowdVolume = 4;   // snd_channel_load_sound's channel and volume
constexpr uint32_t kRecordKind = 11;                  // u8 of the match record

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

}  // namespace

// match_switch_sides_messages @0C0C70D4 (step 0 of the change of ends, table 0C13A2A0): switches sides when the state
// or the toggle word asks for it, sets all four state bytes, clears the resume panel's slots, shows message 19376,
// stops cue 8; with the asset wait mode at -2 loads the crowd sound (584 when the active side is ready, else 460 for
// a match of kind 3 or 459) on channel 11 and plays track 59, 8 or 7; restores the wait mode, refreshes the level
// meter, sets the timer to 660 and runs the next step. After phase 9, with the options' stats flag, the team stats
// panel is drawn and the timer saved. Ends with snd_queues_reset (a tail jump).
void switch_sides_messages(ContextPointer context) {
    constexpr uint32_t kStepHandlers = 0x0C13A2A0;
    {
        GuestFrame frame(16);   // saved r12, r13, pr and the wait mode
        constexpr uint32_t kSavedWaitMode = 0;
        if (load<uint32_t>(match_state(context) + kStateSwitchRequest) == 1 || load<uint32_t>(kSideToggle) != 0) {
            call::match_switch_sides();
            store<uint32_t>(match_state(context) + kStateSwitchRequest, 0);
        }
        call::match_set_state_bytes(1u, 1u, 1u, 1u);
        call::hud_panel_clear_slots(load<uint32_t>(kResumePanel));
        call::hud_show_message_19376();
        call::snd_cue_cmd_8();
        store<uint32_t>(frame[kSavedWaitMode], call::asset_wait_mode_get());
        call::asset_wait_mode_set(static_cast<uint32_t>(-2));
        if ((static_cast<uint32_t>(call::match_active_side_ready()) & 0xFF) != 0) {
            call::snd_channel_load_sound(584u, kCrowdChannel, kCrowdVolume);
            call::snd_play_track(59u);
        } else if (load<uint8_t>(load<uint32_t>(context.address + 0x0C) + kRecordKind) == 3) {
            call::snd_channel_load_sound(460u, kCrowdChannel, kCrowdVolume);
            call::snd_play_track(8u);
        } else {
            call::snd_channel_load_sound(459u, kCrowdChannel, kCrowdVolume);
            call::snd_play_track(7u);
        }
        call::asset_wait_mode_set(load<uint32_t>(frame[kSavedWaitMode]));
        call::hud_refresh_level_meter();
        store<uint32_t>(match_state(context) + kStateTimer, 660);
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t next = load<int16_t>(match_state(context) + kStateStep);
        call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(next)));

        if (load<int16_t>(match_state(context) + kStatePreviousPhase) == 9 &&
            load<int8_t>(load<uint32_t>(context.address + kContextOptions) + kOptionsStatsPanel) != 0) {
            const PushedWords hookArgument{0u};
            call_game(kPanelSlotsHook, 56u, 6u, 60u, 30u);
            const PushedWords panelArguments{10u, 62u};
            call::hud_draw_team_stats_panel(static_cast<uint32_t>(load<uint8_t>(kStatsBytes)),
                      static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 1)),
                      static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 2)), 2u);
            store<uint32_t>(kSavedTimer, load<uint32_t>(match_state(context) + kStateTimer));
        }
    }
    call::snd_queues_reset.tail();
}

// match_team_stats_options_panels @0C0C3752 (step 2 of phase 21): the change-of-ends screen. At timer 410 plays sound
// 96 (when the ends are switched by the option) or 135, clears layers 0 and 1 and the banner rows and draws the team
// stats and options panels; at 200 starts a fade. From 200 on the option marker is drawn and the timer is cut to 0
// (with sound 289) when the current side's start button is pressed alone, or when button 2 is free outside modes 5
// and 8 with neither team user controlled (in 5 and 8 regardless). At 2 the fade timer is set; above 1 the timer
// counts down; the half-time frame count runs to 1000, when the crowd sound of the next half is loaded (497 / track
// 46 or 499 / track 48 by which teams the users control). At 0 the state bytes and the play phase are reset, the next
// period's settings chosen, the switch request toggled, the layers cleared and cue 12 sent. Always draws an empty
// power gauge and clears the resume panel's slots (a tail jump).
void team_stats_options_panels(ContextPointer context) {
    const uint32_t ctx = context.address;
    const auto timer = [&] { return load<uint32_t>(match_state(context) + kStateTimer); };
    {
        GuestFrame frame(20);   // saved r8, r12, r13, pr and the wait mode
        constexpr uint32_t kSavedWaitMode = 0;
        uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(load<uint32_t>(ctx + 0x0C) + 10)));
        if (timer() == 410) {
            const bool switched = load<uint32_t>(kSwitchOption) != 0 &&
                                  load<uint32_t>(match_state(context) + kStateSwitchRequest) == 1;
            call::snd_play_se_command_3(switched ? 96u : 135u);
            call::sprite_layer_clear_flag0_all(0u);
            call::sprite_layer_clear_flag0_all(1u);
            call::hud_clear_banner_rows();
            {
                const PushedWords panelArguments{18u, 38u};
                call::hud_draw_team_stats_panel(static_cast<uint32_t>(load<uint8_t>(kStatsBytes)),
                          static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 1)),
                          static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 2)), 0u);
            }
            call::hud_draw_options_panel();
        }
        if (timer() == 200) {
            call::screen_fade_reset();
            call::screen_fade_start(2u, 400u);
        }
        const auto end_screen = [&] {
            store<uint32_t>(match_state(context) + kStateTimer, 0);
            call::snd_play_se_command_2(289u);
        };
        if (!(static_cast<int32_t>(timer()) > 200)) {
            call::hud_draw_option_marker();
            if (load<uint32_t>(kSideToggle) == 1) side ^= 1;
            const uint32_t shift = (side & 0xFF) * 16;
            if ((op_shld(4, shift) & load<uint32_t>(ctx + kContextHeld)) != 0 &&
                (op_shld(1795, shift) & load<uint32_t>(ctx + kContextPads)) == 0) {
                end_screen();
            }
            if (static_cast<uint32_t>(call::input_button_4_free(2u)) != 0) {
                const int32_t mode = load<int16_t>(match_state(context) + kStateMode);
                if (mode == 5 || mode == 8 ||
                    (load<uint32_t>(load<uint32_t>(ctx + kContextTeams) + kTeamUserControlled) == 0 &&
                     load<uint32_t>(load<uint32_t>(ctx + kContextTeamB) + kTeamUserControlled) == 0)) {
                    end_screen();
                }
            }
        }
        if (timer() == 2) store<uint32_t>(kFadeTimer, 0x000493E0);
        if (static_cast<int32_t>(timer()) > 1) {
            store<uint32_t>(match_state(context) + kStateTimer, timer() - 1);
        }
        constexpr int32_t kHalfTimeEnd = 1000;
        if (!(load<int32_t>(kHalfTimeFrames) > kHalfTimeEnd)) {
            store<uint32_t>(kHalfTimeFrames, load<uint32_t>(kHalfTimeFrames) + 1);
        }
        if (load<int32_t>(kHalfTimeFrames) == kHalfTimeEnd && load<uint32_t>(ctx + kContextTeams) != 0 &&
            load<uint32_t>(ctx + kContextTeamB) != 0) {
            store<uint32_t>(frame[kSavedWaitMode], call::asset_wait_mode_get());
            call::asset_wait_mode_set(static_cast<uint32_t>(-2));
            const bool userA = load<uint32_t>(load<uint32_t>(ctx + kContextTeams) + kTeamUserControlled) != 0;
            const bool userB = load<uint32_t>(load<uint32_t>(ctx + kContextTeamB) + kTeamUserControlled) != 0;
            const int8_t userSide = load<int8_t>(load<uint32_t>(ctx + 0x0C) + 12);
            bool home;
            if (!userA && !userB) {
                home = true;
            } else if (!userA && userSide == 0) {
                home = true;
            } else {
                home = !userB && userSide == 1;
            }
            if (home) {
                call::snd_channel_load_sound(497u, kCrowdChannel, kCrowdVolume);
                call::snd_play_track(46u);
            } else {
                call::snd_channel_load_sound(499u, kCrowdChannel, kCrowdVolume);
                call::snd_play_track(48u);
            }
            call::asset_wait_mode_set(load<uint32_t>(frame[kSavedWaitMode]));
        }
        if (timer() == 0) {
            call::match_set_state_bytes(0u, 0u, 0u, 0u);
            call::match_set_play_phase(0u);
            if (load<uint32_t>(kSwitchOption) != 0) {
                constexpr uint32_t kColumnValues = 0x0C17B66C;
                store<uint32_t>(match_state(context) + kStatePhaseData, 0);
                const uint32_t value = match_state(context) + kStateSettingValue;
                const uint32_t column = static_cast<uint32_t>(call::match_mode_setting_column2()) & 0xFF;
                store<uint32_t>(value, load<uint32_t>(kColumnValues + 4 * column));
                store<uint32_t>(match_state(context) + kStateSettingWord, 0);
            } else {
                constexpr uint32_t kPhaseValues = 0x0C17B620;
                const uint32_t value = match_state(context) + kStatePhaseData;
                const uint32_t code = static_cast<uint32_t>(call::match_phase_stat_code()) & 0xFF;
                store<uint32_t>(value, load<uint32_t>(kPhaseValues + 4 * code));
                store<uint32_t>(match_state(context) + kStateSettingWord, 300);
            }
            const uint32_t request = match_state(context) + kStateSwitchRequest;
            store<uint32_t>(request, load<uint32_t>(request) ^ 1);
            call_game(kClearLayerFlagsThunk);
            call::snd_cue_cmd_12(127u);
        }
        call::hud_draw_power_gauge(0.0f);
    }
    call::hud_panel_clear_slots.tail(load<uint32_t>(kResumePanel));
}

// match_switch_sides_reset_frame @0C0C3A84 (step 0 of phase 21): when the timer runs out, switches sides when asked
// to and clears both teams' pending roles; outside the cup rounds past 4 and modes 5 and 7 the step jumps by two with
// the timer cleared. Otherwise: fades, restarts the display clock (when it is not frozen), loads the voice of the
// current side's team (or the chosen voice set), clears the other side's +28, places the scaled panels and begins an
// event track at the centre; then lines up the 11 players of the side that kicks off (players 0..10 or 11..21) in two
// rows - the first six by their index from x = -2.5, the others from x = -2 - and marks the others gone, gives each
// lined-up player its standing animation (the first one, the keeper, or a random one) and its control marks. Sets up
// the goal replay slot, plays sound 124 outside modes 5 and 7, sets the timer to 360 and runs the next step (a tail
// jump through 0C13A208).
void switch_sides_reset_frame(ContextPointer context) {
    const uint32_t ctx = context.address;
    {
        GuestFrame frame(60);   // saved r8..r13, fr12..fr15, pr and 16 bytes of locals
        const uint32_t timerWord = match_state(context) + kStateTimer;
        const uint32_t before = load<uint32_t>(timerWord);
        store<uint32_t>(timerWord, before - 1);
        if (before != 0) return;

        if (load<uint32_t>(match_state(context) + kStateSwitchRequest) == 1 || load<uint32_t>(kSideToggle) == 1) {
            store<uint32_t>(match_state(context) + kStateSwitchRequest, 0);
            call::match_switch_sides();
        }
        for (uint32_t team = 0;;) {
            call::team_clear_pending_roles(load<uint32_t>(ctx + kContextTeams + 4 * team));
            if (++team >= 2) break;
            loop_back_edge(0x0C0C3AD0);
        }
        const auto side_record = [&](int32_t side) {
            return load<uint32_t>(ctx + 0x0C) + 36 + 36 * static_cast<uint32_t>(side);
        };
        int32_t team = load<int8_t>(side_record(load<int8_t>(kCurrentSide)) + 8);
        const int32_t mode = load<int16_t>(match_state(context) + kStateMode);
        const bool lateCupRound = (mode == 2 || mode == 12) &&
                                  load<int8_t>(load<uint32_t>(0x0C2DB094) + 3) > 4;
        if (!lateCupRound && mode != 5 && mode != 7) {
            store<uint32_t>(match_state(context) + kStateTimer, 0);
            const uint32_t step = match_state(context) + kStateStep;
            store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 2));
            return;
        }

        call::screen_fade_reset();
        constexpr uint32_t kDisplayFrozen = 173, kDisplayClockFlag = 172, kDisplayClock = 168;
        if (load<int8_t>(load<uint32_t>(ctx + kContextDisplay) + kDisplayFrozen) == 0) {
            store<uint8_t>(load<uint32_t>(ctx + kContextDisplay) + kDisplayClockFlag, 0);
            const uint32_t display = load<uint32_t>(ctx + kContextDisplay);
            store<uint32_t>(frame[0], display);
            call::hud_display_apply_clock(display, load<uint32_t>(display + kDisplayClock));
            call::hud_display_state_step(load<uint32_t>(ctx + kContextDisplay));
        }
        const uint32_t record = load<uint32_t>(ctx + 0x0C);
        if (static_cast<int32_t>(load<uint8_t>(record + 35)) == load<int8_t>(kCurrentSide) &&
            static_cast<int32_t>(load<uint8_t>(record + 34)) == team) {
            team = load<uint32_t>(kPendingWord) == 1 ? 39 : 38;
        }
        if (!(team > 38) && team >= 0) {
            call::snd_channel_load_sound(load<uint32_t>(kTeamVoices + 4 * static_cast<uint32_t>(team)), 9u, 32u);
        }
        store<uint32_t>(side_record(1 - load<int8_t>(kCurrentSide)) + 28, 0);
        call::hud_place_scaled_panels();
        call::match_begin_event_track(load<uint32_t>(ctx + kContextWorld), 0.0f, 0x1.d3458cp-4f, 2.0f);

        // The kick-off side's 11 players, from `first` on; six in the front row, five behind.
        const int32_t first = load<int8_t>(kCurrentSide) != 0 ? 11 : 0;
        const int32_t end = first + 11, frontEnd = first + 6;
        for (int32_t index = 0;;) {
            const uint32_t player = load<uint32_t>(ctx + kContextPlayers + 4 * static_cast<uint32_t>(index));
            if (index < first || index >= end) {
                store<uint32_t>(player, 0);
            } else {
                call::player_pose_record_init(player);
                constexpr uint32_t kFlags = 24, kAngle = 44, kMark = 1228, kX = 1136, kY = 1140, kZ = 1144;
                constexpr uint32_t kRole = 17, kSide = 12;
                const int32_t selected = load<int32_t>(kSelectedSide);
                if (selected == -2 || selected == load<int8_t>(player + kSide)) {
                    store<uint32_t>(player + kFlags, load<uint32_t>(player + kFlags) & static_cast<uint32_t>(-161));
                    store<int32_t>(player + kMark, -2);
                } else {
                    store<uint32_t>(player + kFlags, load<uint32_t>(player + kFlags) | 0xA0);
                    store<uint32_t>(player + kMark, load<uint32_t>(kSelectedSide));
                }
                if (load<uint32_t>(kPendingWord) != 0) {
                    store<uint32_t>(player + kAngle, 8192);
                    store<uint32_t>(player + kFlags, load<uint32_t>(player + kFlags) | 0x20);
                    store<uint32_t>(player + kMark, 28);
                } else {
                    store<uint32_t>(player + kAngle, 0);
                }
                store<float>(player + kY, 0.0f);
                const int32_t place = index - first;
                const bool pending = load<uint32_t>(kPendingWord) != 0;
                uint32_t animation;
                if (index < frontEnd) {
                    if (pending) {
                        float x = static_cast<float>(place);
                        x = x + -2.5f;
                        x = x * 1.0f;
                        store<float>(player + kX, x);
                        if (load<float>(player + kX) > 0.0f) {
                            store<uint32_t>(player + kAngle, 0 - load<uint32_t>(player + kAngle));
                        }
                    } else {
                        float x = static_cast<float>(place);
                        x = x + -2.5f;
                        x = x * 0x1.333332p-1f;   // 0.6 (0x3F199999)
                        store<float>(player + kX, x);
                    }
                    store<float>(player + kZ, -1.0f);
                    if (index == first) {
                        animation = 2;
                    } else {
                        animation = load<int8_t>(player + kRole) == 2 ? 1 : 0;
                    }
                    store<uint32_t>(frame[0], animation);
                    call::player_anim_set(player, load<uint32_t>(kResetAnimations + 12 + 4 * animation),
                              load<uint32_t>(player + kFlags), 1.0f, 1.0f);
                } else {
                    if (pending) {
                        float x = static_cast<float>(place - 6);
                        x = x + -2.0f;
                        x = x * 0x1.199998p+0f;   // 1.1 (0x3F8CCCCC)
                        store<float>(player + kX, x);
                        store<uint32_t>(player + kAngle, 0.0f > load<float>(player + kX) ? 14336 : 51200);
                    } else {
                        float x = static_cast<float>(place - 6);
                        x = x + -2.0f;
                        x = x * 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
                        store<float>(player + kX, x);
                    }
                    store<float>(player + kZ, 0.0f);
                    if (load<int8_t>(player + kRole) == 2) {
                        animation = 0;
                    } else {
                        const float random = call::rand_float_abs();
                        animation = op_ftrc(random * 2.0f);
                    }
                    store<uint32_t>(frame[0], animation);
                    call::player_anim_set(player, load<uint32_t>(kResetAnimations + 4 * animation),
                              load<uint32_t>(player + kFlags), 1.0f, 1.0f);
                }
                call::player_anim_frame(player);
            }
            if (++index >= 22) break;
            loop_back_edge(0x0C0C3C12);
        }

        call::player_init_goal_replay_slot(load<uint32_t>(ctx + kContextGoalRecord));
        store<uint8_t>(load<uint32_t>(ctx + kContextGoalRecord) + 206, 13);
        store<uint8_t>(load<uint32_t>(ctx + kContextGoalRecord) + 208, 0);
        call::snd_cue_cmd_8();
        const int32_t modeNow = load<int16_t>(match_state(context) + kStateMode);
        if (modeNow != 5 && modeNow != 7) call::snd_play_se_command_3(124u);
        store<uint32_t>(match_state(context) + kStateTimer, 360);
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    }
    constexpr uint32_t kChangeEndsSteps = 0x0C13A208;
    const int32_t next = load<int16_t>(match_state(context) + kStateStep);
    tail_call_game(load<uint32_t>(kChangeEndsSteps + 4 * static_cast<uint32_t>(next)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C70D4, match_switch_sides_messages, game::match::switch_sides_messages)
VS2_GAME_FUNCTION(0x0C0C3752, match_team_stats_options_panels, game::match::team_stats_options_panels)
VS2_GAME_FUNCTION(0x0C0C3A84, match_switch_sides_reset_frame, game::match::switch_sides_reset_frame)
