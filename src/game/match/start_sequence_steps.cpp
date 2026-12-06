// Steps of the match's start sequence: the line-up hand-over, the side-button check that can skip ahead, the slot
// and fade step that waits for the memory card, the start that recovers the save block and runs the sub-step
// handler, and the step that draws the goal-points panel at frame 30 and sets up the slot records.
//
// The s16 at +6 of the match state is the sequence's step (its handlers are the table at 0C135198) and the byte at
// 0C25B764 records the step last entered.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kStepHandlers = 0x0C135198;
constexpr uint32_t kRecordedStep = 0x0C25B764;
constexpr uint32_t kStateStep = 6;        // s16 of the match state
constexpr uint32_t kStateCountdown = 24;  // s32 of the match state
constexpr uint32_t kDispatchState = 0x0C0975EC, kAttractInterruptReset = 0x0C0A4FE4;
constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC, kClearLayerFlags = 0x0C0E9070;

uint32_t state_of(ContextPointer context) { return MatchContext(context).match_state(); }

int32_t state_step(ContextPointer context) { return load<int16_t>(state_of(context) + kStateStep); }

// Records the state's step at 0C25B764 and counts it up.
void record_and_advance_step(ContextPointer context) {
    store<uint8_t>(kRecordedStep, static_cast<uint8_t>(state_step(context)));
    const uint32_t state = state_of(context);
    store<int16_t>(state + kStateStep, static_cast<int16_t>(load<int16_t>(state + kStateStep) + 1));
}

uint32_t step_handler(ContextPointer context) {
    return load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(state_step(context)));
}

}  // namespace

// match_lineup_dispatch_step @0C0A5F54: match_dispatch_state and match_attract_interrupt_reset; when the latter gives
// 1, runs the panel hook (0, 8, 31, 20, 1) while 0C2DCF1C is clear and clears 0C2DCF20.
void lineup_dispatch_step() {
    constexpr uint32_t kPanelSlotsHook = 0x0C116BE4, kSceneDone = 0x0C2DCF1C, kPanelRequest = 0x0C2DCF20;
    GuestFrame frame(4);   // saved pr
    call_game(kDispatchState);
    if (call_game<uint32_t>(kAttractInterruptReset) != 1) return;
    if (load<uint32_t>(kSceneDone) == 0) {
        PushedWords pushed{1u};
        call_game(kPanelSlotsHook, 0u, 8u, 31u, 20u);
    }
    if (load<uint32_t>(kPanelRequest) != 0) store<uint32_t>(kPanelRequest, 0);
}

// match_scene_side_button_check @0C0A6300: runs the step's handler; when the step's +4 counter did not change, the
// step is positive and not 3, a step was recorded and match_check_side_buttons reports a press, records the step,
// jumps to step 3 with the countdown at 34 and goes on with match_substate_continuation (a tail jump).
void scene_side_button_check(ContextPointer context) {
    constexpr uint32_t kStepHook = 0x0C0A83FA, kCheckSideButtons = 0x0C0A8462, kSubstateContinuation = 0x0C0A83FE;
    constexpr uint32_t kStateCounter = 4;   // s16 of the match state
    constexpr int16_t kSkipStep = 3;
    {
        GuestFrame frame(12);   // saved pr, 8 bytes of locals
        const int16_t counter = load<int16_t>(state_of(context) + kStateCounter);
        call_game(step_handler(context));
        if (load<int16_t>(state_of(context) + kStateCounter) != counter) return;
        const int32_t step = state_step(context);
        if (step <= 0) return;
        if (static_cast<int32_t>(load<uint8_t>(kRecordedStep)) <= 0) return;
        if (step == kSkipStep) return;
        call_game(kStepHook);
        if (call_game<uint32_t>(kCheckSideButtons) == 0) return;
        store<uint8_t>(kRecordedStep, static_cast<uint8_t>(state_step(context)));
        store<int16_t>(state_of(context) + kStateStep, kSkipStep);
        store<uint32_t>(state_of(context) + kStateCountdown, 34);
    }
    tail_call_game(kSubstateContinuation);
}

// match_scene_dispatch_then_reset @0C0A6374: match_dispatch_state, then match_attract_interrupt_reset (a tail jump),
// whose result it returns.
uint32_t scene_dispatch_then_reset() {
    {
        GuestFrame frame(4);   // saved pr
        call_game(kDispatchState);
    }
    return tail_call_game<uint32_t>(kAttractInterruptReset);
}

// match_scene_slots_fade_vmu @0C0A6382: while the byte 0C345FA5 is set, steps the memory card sync (mode 9) and clears
// the byte once it is done. Otherwise puts slots 2 and 3 at (0, 0), clears the sprite layers and loads asset slot 1
// when the countdown is 16, and counts the countdown down; once it was not positive, resets the screen fade, records
// the step and counts it up.
void scene_slots_fade_vmu(ContextPointer context) {
    constexpr uint32_t kCardSyncStep = 0x0C11E920, kAssetSlotUpdate = 0x0C0EC33C, kScreenFadeReset = 0x0C08F618;
    constexpr uint32_t kCardBusy = 0x0C345FA5;
    GuestFrame frame(4);   // saved pr
    if (load<int8_t>(kCardBusy) != 0) {
        if (call_game<uint32_t>(kCardSyncStep, 9u) == 0) return;
        store<uint8_t>(kCardBusy, 0);
        return;
    }
    call_game(kSetSlotPosition, 2u, 0u, 0u);
    call_game(kSetSlotPosition, 3u, 0u, 0u);
    if (load<uint32_t>(state_of(context) + kStateCountdown) == 16) {
        call_game(kClearLayerFlags);
        call_game(kAssetSlotUpdate, 1u);
    }
    const uint32_t state = state_of(context);
    const uint32_t left = load<uint32_t>(state + kStateCountdown);
    store<uint32_t>(state + kStateCountdown, left - 1);
    if (static_cast<int32_t>(left) > 0) return;
    call_game(kScreenFadeReset);
    record_and_advance_step(context);
}

// match_start_sequence_dispatch @0C0A6428: recovers the save block, clears the end request 0C25B770, loads sound 456
// on channel 11 (mode 4), checks the position condition, sends sound cue 8, clears the frame counter 0C29E19E,
// records the step and counts it up, runs match_setup and goes on with the new step's handler (a tail jump).
void start_sequence_dispatch(ContextPointer context) {
    constexpr uint32_t kRecoverBlock = 0x0C076A24, kLoadSound = 0x0C1246BC, kCheckPosCond = 0x0C093D24;
    constexpr uint32_t kSoundCue8 = 0x0C115F4A, kMatchSetup = 0x0C096F1C;
    constexpr uint32_t kEndRequest = 0x0C25B770, kFrameCounter = 0x0C29E19E;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kRecoverBlock);
        store<uint32_t>(kEndRequest, 0);
        call_game(kLoadSound, 456u, 11u, 4u);
        call_game(kCheckPosCond);
        call_game(kSoundCue8);
        store<uint16_t>(kFrameCounter, 0);
        record_and_advance_step(context);
        call_game(kMatchSetup);
    }
    tail_call_game(step_handler(context));
}

// match_frame30_checkpoint_step @0C0A6476: at frame 30 (0C29E19E) draws the table corners, a sprite and the
// goal-points panel (best of the day, points / 50); runs match_dispatch_state; at frame 1 plays global track 4,
// otherwise sends cue 12 when 0C29E124 is 16 below 0C29E134. Once an end request (0C25B770) or an undo request
// (0C2DCEBC) is up: undoes the setup when the state's +76 is set, clears the sprite layers, puts slots 2 and 3 at
// (0, 0), records the step and counts it up, sets up both slot records, enters phase 1, sets the countdown to 120 and
// releases asset group 1 (a tail jump).
void frame30_checkpoint_step(ContextPointer context) {
    constexpr uint32_t kDrawTableCorners = 0x0C0CC788, kSpriteLayerAlloc = 0x0C122798;
    constexpr uint32_t kDrawGoalPointsPanel = 0x0C0E8EAC, kPlayTrackGlobal = 0x0C116066, kSoundCue12 = 0x0C115F88;
    constexpr uint32_t kUndoSetup = 0x0C097610, kInitBothSlotRecords = 0x0C0ABC1E, kSetPhase = 0x0C0A4A48;
    constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;
    constexpr uint32_t kFrameCounter = 0x0C29E19E, kPanelSprite = 0x0C1A6290, kGoalPoints = 0x0C2E486E;
    constexpr uint32_t kGoalOfTheDayBest = 0x0C2E486C, kTrackEnd = 0x0C29E134, kTrackPosition = 0x0C29E124;
    constexpr uint32_t kEndRequest = 0x0C25B770, kUndoRequest = 0x0C2DCEBC;
    {
        GuestFrame frame(4);   // saved pr
        if (load<uint16_t>(kFrameCounter) == 30) {
            call_game(kDrawTableCorners, 1u);
            call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(load<uint8_t>(kPanelSprite + 4)) + 1, 7u, 18771u);
            const int32_t points = game_div(load<int16_t>(kGoalPoints), 50);
            call_game(kDrawGoalPointsPanel, static_cast<int32_t>(load<int16_t>(kGoalOfTheDayBest)), points);
        }
        call_game(kDispatchState);
        if (load<uint16_t>(kFrameCounter) == 1) {
            call_game(kPlayTrackGlobal, 4u);
        } else if (load<uint32_t>(kTrackPosition) == load<uint32_t>(kTrackEnd) - 16) {
            call_game(kSoundCue12, 63u);
        }
        if (load<uint32_t>(kEndRequest) == 0 && load<uint32_t>(kUndoRequest) == 0) return;
        if (load<uint32_t>(state_of(context) + 76) != 0) call_game(kUndoSetup);
        call_game(kClearLayerFlags);
        call_game(kSetSlotPosition, 2u, 0u, 0u);
        call_game(kSetSlotPosition, 3u, 0u, 0u);
        record_and_advance_step(context);
        call_game(kInitBothSlotRecords);
        call_game(kSetPhase, 1u);
        store<uint32_t>(state_of(context) + kStateCountdown, 120);
    }
    tail_call_game(kReleaseAssetGroup, 1u);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A5F54, match_lineup_dispatch_step, game::match::lineup_dispatch_step)
VS2_GAME_FUNCTION(0x0C0A6300, match_scene_side_button_check, game::match::scene_side_button_check)
VS2_GAME_FUNCTION(0x0C0A6374, match_scene_dispatch_then_reset, game::match::scene_dispatch_then_reset)
VS2_GAME_FUNCTION(0x0C0A6382, match_scene_slots_fade_vmu, game::match::scene_slots_fade_vmu)
VS2_GAME_FUNCTION(0x0C0A6428, match_start_sequence_dispatch, game::match::start_sequence_dispatch)
VS2_GAME_FUNCTION(0x0C0A6476, match_frame30_checkpoint_step, game::match::frame30_checkpoint_step)
