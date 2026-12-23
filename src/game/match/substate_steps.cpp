// Two sub-state steps of the match phases that wait for a button press. Each runs the handler of the
// current sub-state (a table indexed by the sub-state halfword at +6 of the match state), and when that
// handler did not change the mode (+4) while a sub-state above zero other than 3 is active, shows the
// side's confirm buttons: if either is pressed the sub-state becomes 3 (remembering the old one in
// 0C25B764) with a 34-frame timer, and the common continuation at 0C0A83FE runs.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "save/functions.h"
#include "sh4ctx.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kStepHandlersB = 0x0C135180;    // table of handlers, indexed by the sub-state
constexpr uint32_t kStepHandlersC = 0x0C1351A8;
constexpr uint32_t kRememberedSubstate = 0x0C25B764;  // u8: the sub-state before the pressed-button one
constexpr uint32_t kFrameCounter = 0x0C29E19E;     // u16

constexpr uint32_t kMode = 0x04;                   // match state: s16
constexpr uint32_t kSubstate = 0x06;               // match state: s16
constexpr uint32_t kTimer = 0x18;                  // match state: s32
constexpr int32_t kPressedSubstate = 3;
constexpr int32_t kPressedFrames = 34;
constexpr int32_t kNoFrameLimit = -1;

// `frameLimit` is the highest value of the frame counter at which the buttons are still looked at
// (kNoFrameLimit: always).
void run_button_step(ContextPointer context, uint32_t handlers, int32_t frameLimit) {
    const uint32_t stateAddress = load<uint32_t>(context.address + 0x34);
    const int32_t mode = load<int16_t>(stateAddress + kMode);
    {
        GuestFrame frame(12);    // pr and two locals
        const int32_t substate = load<int16_t>(stateAddress + kSubstate);
        call_game(load<uint32_t>(handlers + 4 * static_cast<uint32_t>(substate)));
        if (mode != load<int16_t>(load<uint32_t>(context.address + 0x34) + kMode)) return;
        if (frameLimit != kNoFrameLimit && load<uint16_t>(kFrameCounter) > static_cast<uint32_t>(frameLimit)) return;
        const int32_t current = load<int16_t>(load<uint32_t>(context.address + 0x34) + kSubstate);
        if (current <= 0) return;
        if (load<uint8_t>(kRememberedSubstate) == 0) return;
        if (current == kPressedSubstate) return;
        call::match_step_dispatch_hook_noop();
        if (static_cast<uint32_t>(call::match_check_side_buttons()) == 0) return;
        const uint32_t state = load<uint32_t>(context.address + 0x34);
        store<uint8_t>(kRememberedSubstate, static_cast<uint8_t>(load<int16_t>(state + kSubstate)));
        store<int16_t>(load<uint32_t>(context.address + 0x34) + kSubstate, kPressedSubstate);
        store<int32_t>(load<uint32_t>(context.address + 0x34) + kTimer, kPressedFrames);
    }
    call::match_substate_continuation.tail();
}

}  // namespace

// match_sub_state_step_b @0C0A5E9E: no frame limit.
void substate_step_b(ContextPointer context) { run_button_step(context, kStepHandlersB, kNoFrameLimit); }

// match_sub_state_step_c @0C0A6592: only while the frame counter at 0C29E19E is at most 1885.
void substate_step_c(ContextPointer context) { run_button_step(context, kStepHandlersC, 1885); }

// match_countdown_tick @0C0A6670: the fade/hold step shown after a kickoff scene. Keeps both overlay
// slots (2 and 3) at the origin; when the step timer (+0x18 of the match state) is 16 it loads the
// sound 507 on channel 10 and updates the asset slot picked by the byte at 0C2DB4B4, when it is 8 it
// redraws the controller's +36 record; then counts the timer down and, when it is no longer positive,
// resets the event block and advances to the next sub-state (remembering the old one).
void countdown_tick(ContextPointer context) {
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;   // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kNoopWithByte = 0x0C116C40;       // match_countdown_tick_hook_noop(value)
    constexpr uint32_t kAssetByIndex = 0x0C193040;       // u16 per index: the asset entry
    constexpr uint32_t kAssetIndex = 0x0C2DB4B4;         // u8
    constexpr uint32_t kDisplayRecord = 0x24;            // controller: record shown at timer 8
    constexpr uint32_t kRecordByte = 2;                  // that record: u8
    constexpr int32_t kLoadTimer = 16, kRedrawTimer = 8;
    constexpr int32_t kSoundId = 507, kSoundChannel = 10, kSoundVolume = 32;
    constexpr int32_t kOverlayLeft = 2, kOverlayRight = 3;
    constexpr uint32_t kNoopBias = 16;

    GuestFrame frame(4);    // pr
    call::gfx_set_slot_position(kOverlayLeft, 0, 0);
    call::gfx_set_slot_position(kOverlayRight, 0, 0);
    const int32_t timer = load<int32_t>(load<uint32_t>(context.address + 0x34) + kTimer);
    if (timer == kLoadTimer) {
        call::snd_channel_load_sound(kSoundId, kSoundChannel, kSoundVolume);
        call_game(kClearSpriteFlags);
        const uint32_t index = load<uint8_t>(kAssetIndex);
        call::asset_slot_update(static_cast<uint32_t>(load<uint16_t>(kAssetByIndex + 2 * index)));
    } else if (timer == kRedrawTimer) {
        call::hud_display_read_clock(load<uint32_t>(context.address + kDisplayRecord));
        const uint32_t record = load<uint32_t>(context.address + kDisplayRecord);
        call_game(kNoopWithByte, static_cast<uint32_t>(load<uint8_t>(record + kRecordByte)) + kNoopBias);
    }
    const uint32_t state = load<uint32_t>(context.address + 0x34);
    const int32_t remaining = load<int32_t>(state + kTimer) - 1;
    store<int32_t>(state + kTimer, remaining);
    if (remaining > 0) return;
    call::screen_fade_reset();
    const uint32_t substate = load<uint32_t>(context.address + 0x34) + kSubstate;
    store<uint8_t>(kRememberedSubstate, static_cast<uint8_t>(load<int16_t>(substate)));
    const uint32_t next = load<uint32_t>(context.address + 0x34) + kSubstate;
    store<int16_t>(next, static_cast<int16_t>(load<int16_t>(next) + 1));
}

// Sub-states 1 and 2 of table C appear to run a demonstration match: as in the attract sequence's demonstration
// scene (attract.cpp) the match is driven by match_dispatch_state, timed by the frame counter at 0C29E19E and ended
// by the flag at 0C2DCEBC, and a button press interrupts it (substate_step_c, while the counter is at most 1885).

// match_demo_match_start @0C0A66F4 (sub-state 1): recovers the save block, clears the end request (0C25B770), loads
// sound 455 on channel 11, resets the frame counter, advances to sub-state 2 (remembering this one), runs one match
// frame, clears the byte +209 of the controller's +0x1C record and runs the new sub-state's handler at once; then
// clears the current goal's goal-of-the-day points.
void demo_match_start(ContextPointer context) {
    constexpr uint32_t kEndRequest = 0x0C25B770;         // u32: set to end the demonstration
    constexpr uint32_t kGoalPoints = 0x0C2E4878;         // u32: goal-of-the-day points of the current goal
    constexpr uint32_t kSlotRecord = 0x1C;               // controller: record whose byte +209 is cleared
    constexpr uint32_t kSlotRecordByte = 209;
    constexpr int32_t kSoundId = 455, kSoundChannel = 11, kSoundMode = 4;
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };

    GuestFrame frame(8);    // r13 and pr
    call::save_recover_block();
    store<uint32_t>(kEndRequest, 0);
    call::snd_channel_load_sound(kSoundId, kSoundChannel, kSoundMode);
    call::match_check_pos_cond();
    call::snd_cue_cmd_8();
    store<uint16_t>(kFrameCounter, 0);
    store<uint8_t>(kRememberedSubstate, static_cast<uint8_t>(load<int16_t>(state() + kSubstate)));
    const uint32_t substate = state() + kSubstate;
    store<int16_t>(substate, static_cast<int16_t>(load<int16_t>(substate) + 1));
    call::match_setup();
    store<uint8_t>(load<uint32_t>(context.address + kSlotRecord) + kSlotRecordByte, 0);
    const int32_t next = load<int16_t>(state() + kSubstate);
    call_game(load<uint32_t>(kStepHandlersC + 4 * static_cast<uint32_t>(next)));
    store<uint32_t>(kGoalPoints, 0);
}

// match_demo_match_step @0C0A67A4 (sub-state 2): draws the score row once the frame counter has started, runs the
// match and starts track 3 on its first frame. It ends when the end request (0C25B770) or the match-over flag
// (0C2DCEBC) is set: a pending word at 0C2E46F8 is first only cleared; otherwise the demonstration's assets are
// released, the banners reset, both overlay slots put at the origin, the sub-state advanced (remembering this one),
// the slot records and the event block reset and the match set to phase 2 with a 16-frame timer.
void demo_match_step(ContextPointer context) {
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;   // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kEndRequest = 0x0C25B770;         // u32
    constexpr uint32_t kMatchOver = 0x0C2DCEBC;          // u32
    constexpr uint32_t kPendingWord = 0x0C2E46F8;        // u32: when set, ending only clears it
    constexpr uint32_t kAssetByIndex = 0x0C193040;       // u16 per index: the asset entry
    constexpr uint32_t kAssetIndex = 0x0C2DB4B4;         // u8
    constexpr uint32_t kGroupByIndex = 0x0C165254;       // u32 per index: asset group
    constexpr uint32_t kGroupIndex = 0x0C2DCEB8;         // u32
    constexpr uint32_t kSetupDone = 76;                  // match state: u32, non-zero once the match setup ran
    constexpr int32_t kTrack = 3, kNextPhase = 2, kPhaseFrames = 16;
    constexpr int32_t kOverlayLeft = 2, kOverlayRight = 3;
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };

    GuestFrame frame(4);    // pr
    if (load<uint16_t>(kFrameCounter) > 0) call::hud_draw_score_row();
    call::match_dispatch_state();
    if (load<uint16_t>(kFrameCounter) == 1) call::snd_play_track_global(kTrack);
    if (load<uint32_t>(kEndRequest) == 0 && load<uint32_t>(kMatchOver) == 0) return;
    if (load<uint32_t>(kPendingWord) != 0) {
        store<uint32_t>(kPendingWord, 0);
        return;
    }
    if (load<uint32_t>(state() + kSetupDone) != 0) call::match_undo_setup();
    call_game(kClearSpriteFlags);
    const uint32_t index = load<uint8_t>(kAssetIndex);
    call::asset_slot_update(static_cast<uint32_t>(load<uint16_t>(kAssetByIndex + 2 * index)));
    call::asset_group_release_all(load<uint32_t>(kGroupByIndex + 4 * load<uint32_t>(kGroupIndex)));
    call::hud_reset_banners();
    call::gfx_set_slot_position(kOverlayLeft, 0, 0);
    call::gfx_set_slot_position(kOverlayRight, 0, 0);
    store<uint8_t>(kRememberedSubstate, static_cast<uint8_t>(load<int16_t>(state() + kSubstate)));
    const uint32_t substate = state() + kSubstate;
    store<int16_t>(substate, static_cast<int16_t>(load<int16_t>(substate) + 1));
    call::match_init_both_slot_records();
    call::screen_fade_reset();
    call::match_set_phase(kNextPhase);
    store<int32_t>(state() + kTimer, kPhaseFrames);
}

// match_end_to_scene @0C0C7582: the match-end timer (+0x20 of the match state) counts down while
// positive; when it is zero a pending request (the byte at 0C345FA6) first has to be reported done by
// vmu_card_sync_step(1), after which it is cleared. With no request outstanding the state block is
// re-initialised, the match-over flag is set and the scene switches: mode 6 when the match state's +80
// is 6, mode 5 when the goal-of-the-day halfword (0C2E486C) is set, otherwise mode 1. Modes 6 and 5
// leave a 16-frame step timer, mode 1 a 120-frame one. Finally the gauge layers are reset and the
// state bytes cleared (a tail call).
void end_to_scene(ContextPointer context) {
    constexpr uint32_t kPendingRequest = 0x0C345FA6;     // u8
    constexpr uint32_t kMatchOver = 0x0C2DCEBC;          // u32 flag
    constexpr uint32_t kGoalOfDayBest = 0x0C2E486C;      // s16, non-zero when the day's best goal was beaten
    constexpr uint32_t kSceneSelector = 80;              // match state: s32
    constexpr uint32_t kEndTimer = 0x20;                 // match state: s32
    constexpr int32_t kSelectorSixth = 6;
    constexpr int32_t kModeSixth = 6, kModeBest = 5, kModePlain = 1;
    constexpr int32_t kShortTimer = 16, kLongTimer = 120;
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };
    {
        GuestFrame frame(8);    // r13 and pr
        const int32_t counting = load<int32_t>(state() + kEndTimer);
        if (counting > 0) store<int32_t>(state() + kEndTimer, load<int32_t>(state() + kEndTimer) - 1);
        if (load<int32_t>(state() + kEndTimer) != 0) return;
        if (load<int8_t>(kPendingRequest) != 0) {
            if (static_cast<uint32_t>(call::vmu_card_sync_step(1u)) == 0) return;
            store<uint8_t>(kPendingRequest, 0);
            return;
        }
        call::match_init_state_block();
        store<uint32_t>(kMatchOver, 1);
        if (load<int32_t>(state() + kSceneSelector) == kSelectorSixth) {
            call::match_set_phase(kModeSixth);
            store<int32_t>(state() + kTimer, kShortTimer);
        } else if (load<int16_t>(kGoalOfDayBest) != 0) {
            call::match_set_phase(kModeBest);
            store<int32_t>(state() + kTimer, kShortTimer);
        } else {
            call::match_set_phase(kModePlain);
            store<int32_t>(state() + kTimer, kLongTimer);
        }
        call::hud_reset_gauge_layers();
    }
    call::match_set_state_bytes.tail(0u, 0u, 0u, 0u);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A5E9E, match_substate_step_no_frame_limit, game::match::substate_step_b)
VS2_GAME_FUNCTION(0x0C0A6592, match_substate_step_until_frame_1885, game::match::substate_step_c)
VS2_GAME_FUNCTION(0x0C0A6670, match_countdown_tick, game::match::countdown_tick)
VS2_GAME_FUNCTION(0x0C0C7582, match_end_to_scene, game::match::end_to_scene)
VS2_GAME_FUNCTION(0x0C0A66F4, match_demo_match_start, game::match::demo_match_start)
VS2_GAME_FUNCTION(0x0C0A67A4, match_demo_match_step, game::match::demo_match_step)
