// Small steps of the match scene and its sub-states: counters of the match state, the hand-over to the next step
// through the step table, a set-up and release of the match's sound channels and asset groups, and the reset of a
// message record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kStateStepCounter = 6;   // s16 of the match state, counted up by the scene steps
constexpr uint32_t kStateStep = 20;         // s16 of the match state: the step of the current phase

// Counts up the s16 at `offset` of the match state.
void count_up_state_field(ContextPointer context, uint32_t offset) {
    const uint32_t state = MatchContext(context).match_state();
    store<int16_t>(state + offset, static_cast<int16_t>(load<int16_t>(state + offset) + 1));
}

}  // namespace

// match_scene_setup_counter @0C0A6284: runs match_setup, records the low byte of the state's step counter at
// 0C25B764, then counts the counter up.
void scene_setup_counter(ContextPointer context) {
    constexpr uint32_t kMatchSetup = 0x0C096F1C, kRecordedStep = 0x0C25B764;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kMatchSetup);
    }
    const uint32_t state = MatchContext(context).match_state();
    store<uint8_t>(kRecordedStep, static_cast<uint8_t>(load<int16_t>(state + kStateStepCounter)));
    count_up_state_field(context, kStateStepCounter);
}

// match_scene_pick_active_slot @0C0A62A2: match_pick_active_slot and match_dispatch_state, then match_undo_setup
// (a tail jump) when the word at 0C2DCEBC is set.
void scene_pick_active_slot() {
    constexpr uint32_t kPickActiveSlot = 0x0C0AD494, kDispatchState = 0x0C0975EC, kUndoSetup = 0x0C097610;
    constexpr uint32_t kUndoRequest = 0x0C2DCEBC;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kPickActiveSlot);
        call_game(kDispatchState);
    }
    if (load<uint32_t>(kUndoRequest) != 0) tail_call_game(kUndoSetup);
}

// match_reset_vars_release_slots @0C0A7FAA: resets the match variables, clears the sprite layers' flags, releases
// asset group 25, copies the settings byte 0C2DB4B4 to 0C349F2A and updates the asset slot the table at 0C1A191C
// gives for it, sets the bytes 0C349F1E / 0C349F1F to 20 and 1 and counts the state's step counter up.
void reset_vars_release_slots(ContextPointer context) {
    constexpr uint32_t kResetVars = 0x0C11904C, kClearLayerFlags = 0x0C122CC0;
    constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C, kUpdateAssetSlot = 0x0C0EC33C;
    constexpr uint32_t kSettingsByte = 0x0C2DB4B4, kChosenByte = 0x0C349F2A, kSlotTable = 0x0C1A191C;
    constexpr uint32_t kTimerByte = 0x0C349F1E, kFlagByte = 0x0C349F1F;
    constexpr uint32_t kAssetGroup = 25;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kResetVars, 0u);
        call_game(kClearLayerFlags);
        call_game(kReleaseAssetGroup, kAssetGroup);
        store<uint8_t>(kChosenByte, load<uint8_t>(kSettingsByte));
        call_game(kUpdateAssetSlot, static_cast<uint32_t>(load<uint8_t>(kSlotTable + load<uint8_t>(kChosenByte))));
        store<uint8_t>(kTimerByte, 20);
        store<uint8_t>(kFlagByte, 1);
    }
    count_up_state_field(context, kStateStepCounter);
}

// match_substate_continuation @0C0A83FE: player_reset_slot_request for each of the two sides whose request word
// (0C25B768 + 4 * side) is 1.
void reset_requested_slots() {
    constexpr uint32_t kResetSlotRequest = 0x0C0CD2C0, kRequests = 0x0C25B768;
    constexpr uint32_t kSides = 2;
    GuestFrame frame(20);   // saved r10..r13 and pr
    for (uint32_t side = 0;;) {
        if (load<uint32_t>(kRequests + 4 * side) == 1) call_game(kResetSlotRequest, side);
        if (++side >= kSides) break;
        loop_back_edge(0x0C0A8410);
    }
}

// match_play_phase_after_cue_127 @0C0C4936: sound cue 12 with argument 127, then match_set_play_phase(0) (a tail
// jump).
void play_phase_after_cue() {
    constexpr uint32_t kSoundCue12 = 0x0C115F88, kSetPlayPhase = 0x0C0BD8FA;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kSoundCue12, 127u);
    }
    tail_call_game(kSetPlayPhase, 0u);
}

// match_step_advance_then_jump_field20 @0C0C581A (step 0 of the competition-end phase): counts the state's step up and
// jumps to the handler the table at 0C13A258 holds for the new step.
void advance_step_and_dispatch(ContextPointer context) {
    constexpr uint32_t kStepHandlers = 0x0C13A258;
    count_up_state_field(context, kStateStep);
    const int32_t step = load<int16_t>(MatchContext(context).match_state() + kStateStep);
    tail_call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(step)));
}

// match_snd_channel_release_step @0C0C59BE: releases sound channels 10 down to 5, then goes on with
// match_release_assets_and_switch (a tail jump).
void release_channels_and_switch() {
    constexpr uint32_t kReleaseChannel = 0x0C124834, kReleaseAssetsAndSwitch = 0x0C084876;
    {
        GuestFrame frame(8);   // saved r13 and pr
        for (uint32_t channel = 10; channel >= 5; --channel) call_game(kReleaseChannel, channel);
    }
    tail_call_game(kReleaseAssetsAndSwitch);
}

// match_reset_message_fields @0C094904: clears the words +0, +4, +12, +16, +20 and +28 of a message record, sets +24
// to -2 and +36 to the word at 0C134428 + 4.
void reset_message_fields(uint32_t record) {
    constexpr uint32_t kDefaults = 0x0C134428;
    store<uint32_t>(record + 12, 0);
    store<uint32_t>(record + 16, 0);
    store<uint32_t>(record + 20, 0);
    store<uint32_t>(record + 4, 0);
    store<uint32_t>(record + 28, 0);
    store<uint32_t>(record + 36, load<uint32_t>(kDefaults + 4));
    store<int32_t>(record + 24, -2);
    store<uint32_t>(record + 0, 0);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A6284, match_scene_setup_counter, game::match::scene_setup_counter)
VS2_GAME_FUNCTION(0x0C0A62A2, match_scene_pick_active_slot, game::match::scene_pick_active_slot)
VS2_GAME_FUNCTION(0x0C0A7FAA, match_reset_vars_release_slots, game::match::reset_vars_release_slots)
VS2_GAME_FUNCTION(0x0C0A83FE, match_substate_continuation, game::match::reset_requested_slots)
VS2_GAME_FUNCTION(0x0C0C4936, match_play_phase_after_cue_127, game::match::play_phase_after_cue)
VS2_GAME_FUNCTION(0x0C0C581A, match_step_advance_then_jump_field20, game::match::advance_step_and_dispatch)
VS2_GAME_FUNCTION(0x0C0C59BE, match_snd_channel_release_step, game::match::release_channels_and_switch)
VS2_GAME_FUNCTION(0x0C094904, match_reset_message_fields, game::match::reset_message_fields)
