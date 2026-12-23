// The steps of the phases that close a match: the dispatchers that run the current step (the state's s16 at +20) from
// a phase's step table, and the small steps those tables list - releasing the match's assets, waiting out a timer,
// closing the side's game and the pass through the button screen.
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

// Fields of the match state.
constexpr uint32_t kStateMode = 8;    // s16
constexpr uint32_t kStatePhase = 18;  // s16
constexpr uint32_t kStateStep = 20;   // s16: the step of the current phase
constexpr uint32_t kStateEndTimer = 28, kStateTimer = 32;  // words: frames
constexpr uint32_t kStateSwitched = 84;  // word

// Step tables.
constexpr uint32_t kReleaseSteps = 0x0C13A214, kFadeSteps = 0x0C13A24C, kResultSteps = 0x0C13A2B0;

constexpr uint32_t kHudAssetGroup = 10;
constexpr uint32_t kSlotFrames = 20;

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

void next_step(ContextPointer context) {
    const uint32_t step = match_state(context) + kStateStep;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
}

// Goes on, as a tail call, with the step the phase's table lists.
void run_step(ContextPointer context, uint32_t table) {
    const int32_t step = load<int16_t>(match_state(context) + kStateStep);
    tail_call_game(load<uint32_t>(table + 4 * static_cast<uint32_t>(step)));
}

// Counts the state's timer down; true when it had run out.
bool timer_ran_out(ContextPointer context) {
    const uint32_t timer = match_state(context) + kStateTimer;
    const uint32_t frames = load<uint32_t>(timer);
    store<uint32_t>(timer, frames - 1);
    return frames == 0;
}

void release_stadium_group() {
    constexpr uint32_t kStadium = 0x0C2DCEB8, kStadiumGroups = 0x0C165254;  // word; asset group per stadium
    call::asset_group_release_all(load<uint32_t>(kStadiumGroups + 4 * load<uint32_t>(kStadium)));
}

}  // namespace

// match_step_jump_field20_near_release @0C0C40B6
void release_step_dispatch(ContextPointer context) { run_step(context, kReleaseSteps); }
// match_step_jump_field20_near_fade @0C0C57EC
void fade_step_dispatch(ContextPointer context) { run_step(context, kFadeSteps); }
// match_step_jump_field20_near_result @0C0C7652
void result_step_dispatch(ContextPointer context) { run_step(context, kResultSteps); }

// match_step_advance_field20 @0C0C57FA
void advance_step(ContextPointer context) { next_step(context); }

// match_formation_counter_bump @0C0C20DC: counts up the formation step.
void bump_formation_step() {
    constexpr uint32_t kFormationStep = 0x0C29E19E;  // s16
    store<int16_t>(kFormationStep, static_cast<int16_t>(load<int16_t>(kFormationStep) + 1));
}

// match_release_assets_and_advance_step @0C0C40C4: releases the match's assets and sets a wait of 300 frames.
void release_assets_step(ContextPointer context) {
    constexpr uint32_t kWaitFrames = 300;
    {
        const GuestFrame frame(4);  // pr
        call::match_release_assets();
    }
    store<uint32_t>(match_state(context) + kStateTimer, kWaitFrames);
    next_step(context);
}

// match_countdown_then_advance_step @0C0C40DE
void countdown_step(ContextPointer context) {
    if (timer_ran_out(context)) next_step(context);
}

// match_close_game_and_release_slot @0C0C4118: switches the sides, stores the bracket entry, closes the side's game,
// releases the hud's and the stadium's assets and goes on to slot 5 with fresh player state.
void close_game_step(ContextPointer context) {
    constexpr uint32_t kStoreBracketEntry = 0x0C1096D0;  // competition_store_bracket_entry(record)
    constexpr uint32_t kCompetitionRecord = 0x0C2E4B74;  // word
    constexpr uint32_t kContextActionRecord = 28;        // word
    constexpr uint32_t kNextSlot = 5;
    {
        const GuestFrame frame(4);  // pr
        call::match_switch_sides();
        store<uint32_t>(match_state(context) + kStateSwitched, 0);
        call_game(kStoreBracketEntry, load<uint32_t>(kCompetitionRecord));
        call::match_close_current_side_game(0u);
        call::asset_group_release_all(kHudAssetGroup);
        release_stadium_group();
        call::hud_reset_banners();
        call::match_select_slot(kNextSlot);
        store<uint32_t>(match_state(context) + kStateEndTimer, kSlotFrames);
    }
    call::player_init_state_from_slot_record.tail(load<uint32_t>(context.address + kContextActionRecord));
}

// match_switch_sides_gauge_reset @0C0C7660: switches the sides when they are to be switched, resets the slot state
// (and the gauge in phase 9), sets a wait of 65 frames and runs the next step at once.
void switch_sides_step(ContextPointer context) {
    constexpr uint32_t kSwitchRequest = 0x0C25B780;     // word: 1 to switch
    constexpr uint32_t kWaitFrames = 65;
    {
        const GuestFrame frame(4);  // pr
        if (load<uint32_t>(match_state(context) + kStateSwitched) == 1 || load<uint32_t>(kSwitchRequest) == 1) {
            call::match_switch_sides();
            store<uint32_t>(match_state(context) + kStateSwitched, 0);
        }
        call::match_set_state_bytes(2u, 0u, 0u, 0u);
        if (load<int16_t>(match_state(context) + kStatePhase) == 9) call::hud_reset_gauge_layers();
        store<uint32_t>(match_state(context) + kStateTimer, kWaitFrames);
        next_step(context);
    }
    run_step(context, kResultSteps);
}

// match_release_and_banner_reset @0C0C76B6: once the wait is over, clears the sprite layers, releases the hud's and
// the stadium's assets, updates the panel meter and goes back to slot 0.
void release_hud_step(ContextPointer context) {
    constexpr uint32_t kBannerWord = 0x0C2E1F88, kPanelRecord = 0x0C2E4974;  // words
    const GuestFrame frame(8);  // r13 and pr
    if (!timer_ran_out(context)) return;
    call::hud_free_sprite_18403();
    for (uint32_t layer : {0u, 1u, 2u, 3u, 5u}) call::sprite_layer_clear_flag0_all(layer);
    store<uint32_t>(kBannerWord, 0);
    call::asset_group_release_all(kHudAssetGroup);
    release_stadium_group();
    call::hud_reset_banners();
    call::hud_panel_update_meter(load<uint32_t>(kPanelRecord));
    call::match_select_slot(0u);
    store<uint32_t>(match_state(context) + kStateEndTimer, kSlotFrames);
}

// match_input_button_screen_step @0C0C3E5E: the winner's screen. Plays the side's announcement 240 frames before the
// end and the crowd after the announcement's own delay; when the time is up, or the side presses one of its buttons,
// starts the fade out and moves on.
void button_screen_step(ContextPointer context) {
    constexpr uint32_t kScreenSide = 0x0C25B785;       // s8
    constexpr uint32_t kSpecialWinner = 0x0C2855CC;    // word
    constexpr uint32_t kAnnouncements = 0x0C17B6F8;    // pairs of words: delay, effect
    constexpr uint32_t kRecordTeam = 34, kRecordSide = 35;  // u8 of the match record
    constexpr uint32_t kSlotTeam = 8;                  // s8 of a side's slot record
    constexpr int32_t kChampion = 38, kSpecialChampion = 39;
    constexpr uint32_t kAnnounceFrame = 240, kCrowdEffect = 88;
    constexpr uint32_t kFadeKind = 2, kFadeFrames = 30, kAfterFadeFrames = 32;

    const GuestFrame frame(12);  // r12, r13 and pr
    const int32_t buttonSide = load<int8_t>(kScreenSide);
    call::match_anim_frame_wrapper();
    if (load<int16_t>(match_state(context) + kStateMode) != 0) {
        const int32_t side = load<int8_t>(kScreenSide);
        const MatchRecord record(context);
        int32_t announcement = load<int8_t>(record.slot_at(static_cast<uint32_t>(side)) + kSlotTeam);
        if (load<uint8_t>(record.address() + kRecordSide) == side && load<uint8_t>(record.address() + kRecordTeam) == announcement) {
            announcement = load<uint32_t>(kSpecialWinner) == 1 ? kSpecialChampion : kChampion;
        }
        const uint32_t entry = kAnnouncements + 8 * static_cast<uint32_t>(announcement);
        if (load<uint32_t>(match_state(context) + kStateTimer) == kAnnounceFrame) {
            call::snd_play_se_command_3(load<uint32_t>(entry + 4));
        }
        if (load<uint32_t>(match_state(context) + kStateTimer) == kAnnounceFrame - load<uint32_t>(entry)) {
            call::snd_play_se_command_3(kCrowdEffect);
        }
    }

    const uint32_t timer = match_state(context) + kStateTimer;
    const uint32_t remaining = load<uint32_t>(timer) - 1;
    store<uint32_t>(timer, remaining);
    if (remaining != 0 && static_cast<uint32_t>(call::input_button_4_free(buttonSide)) == 0 &&
        static_cast<uint32_t>(call::input_button_2_free(buttonSide)) == 0) {
        return;
    }
    call::screen_fade_reset();
    call::screen_fade_start(kFadeKind, kFadeFrames);
    store<uint32_t>(match_state(context) + kStateTimer, kAfterFadeFrames);
    call::snd_cue_cmd_12(kFadeFrames);
    next_step(context);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C40B6, match_step_jump_field20_near_release, game::match::release_step_dispatch)
VS2_GAME_FUNCTION(0x0C0C57EC, match_step_jump_field20_near_fade, game::match::fade_step_dispatch)
VS2_GAME_FUNCTION(0x0C0C7652, match_step_jump_field20_near_result, game::match::result_step_dispatch)
VS2_GAME_FUNCTION(0x0C0C57FA, match_step_advance_field20, game::match::advance_step)
VS2_GAME_FUNCTION(0x0C0C20DC, match_formation_counter_bump, game::match::bump_formation_step)
VS2_GAME_FUNCTION(0x0C0C40C4, match_release_assets_and_advance_step, game::match::release_assets_step)
VS2_GAME_FUNCTION(0x0C0C40DE, match_countdown_then_advance_step, game::match::countdown_step)
VS2_GAME_FUNCTION(0x0C0C4118, match_close_game_and_release_slot, game::match::close_game_step)
VS2_GAME_FUNCTION(0x0C0C7660, match_switch_sides_gauge_reset, game::match::switch_sides_step)
VS2_GAME_FUNCTION(0x0C0C76B6, match_release_and_banner_reset, game::match::release_hud_step)
VS2_GAME_FUNCTION(0x0C0C3E5E, match_input_button_screen_step, game::match::button_screen_step)
