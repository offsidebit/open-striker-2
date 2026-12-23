// The countdown screen shown when a side's game has ended (presumably the
// "continue?" screen): the match state's timer (+0x20, frames) counts down
// with a seconds banner. The side's confirm button closes the side's game and
// starts over with slot 1; when the timer runs out a message box is shown and
// the match either goes on with slot 3 (when the slot timing check passes) or
// moves to phase 17.
//
// The buttons come from the pad-mask table at 0C192EC8 (44 bytes per entry,
// the entry chosen by the side's list word): word +4 confirms, words +8, +12
// and +16 hurry the countdown along to the end of the current second.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/functions.h"
#include "sh4ctx.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kHoldTimer = 0x0C25ABD4;          // word: while nonzero the timer is held at its start
constexpr uint32_t kPadMasks = 0x0C192EC8;
constexpr uint32_t kPadMaskEntry = 44;
constexpr uint32_t kConfirmMask = 4, kHurryMasks[] = {8, 12, 16};
constexpr uint32_t kStadiumGroups = 0x0C165254;      // asset group per stadium
constexpr uint32_t kStadium = 0x0C2DCEB8;            // u32

constexpr uint32_t kContextFlags = 0x18;             // controller: record with a u8 flag at +125
constexpr uint32_t kContextPad = 0x44;               // controller: u32 pad word
constexpr uint32_t kContextSideLists = 0x5C;         // controller: per-side pointer to the list word
constexpr uint32_t kFlagsStripByte = 125;
constexpr uint32_t kStateNextTimer = 0x1C, kStateTimer = 0x20, kStateMode = 0x12, kStateValue50 = 0x50;
constexpr uint32_t kSlotByte6 = 0x06;

constexpr int32_t kStartFrames = 660, kHurryLimit = 540, kFramesPerSecond = 60, kTickMark = 55;
constexpr int16_t kModeStrip = 9;
constexpr uint32_t kHurryEffect = 287;
constexpr uint32_t kMenuGroup = 10;
constexpr uint32_t kRestartSlot = 1, kContinueSlot = 3;
constexpr uint32_t kRestartMode = 0, kContinueMode = 2;
constexpr uint32_t kNextScreenFrames = 20;
constexpr uint32_t kTimeUpPhase = 17;
constexpr uint32_t kTitleSound = 461, kTitleChannel = 11, kTitleBank = 4, kTitleTrack = 9;
constexpr uint32_t kValue50AfterTimeUp = 6;

enum class Leave { Return, PlayTitleMusic, TimeUpPhase };

// Releases the screen and starts over: the state bytes, the menu and stadium
// asset groups, the banners, the slot and the next screen's timer.
void leave_screen(ContextPointer context, uint32_t mode, uint32_t slot) {
    call::match_set_state_bytes(mode, 0, 0, 0);
    call::asset_group_release_all(kMenuGroup);
    call::asset_group_release_all(load<uint32_t>(kStadiumGroups + 4 * load<uint32_t>(kStadium)));
    call::hud_reset_banners();
    call::match_select_slot(slot);
    store<uint32_t>(MatchContext(context).match_state() + kStateNextTimer, kNextScreenFrames);
}

// Everything up to the tail calls, with MACL pushed on entry and popped before them.
Leave step_screen(ContextPointer context) {
    const SavedMacl savedMacl;
    // Saved r11..r13, pr, macl and a local.
    GuestFrame frame(24);
    const MatchContext match(context);
    const MatchRecord record(context);
    const int8_t slot = record.current_slot();
    const uint32_t list = load<uint32_t>(context.address + kContextSideLists + 4 * static_cast<uint32_t>(slot));
    const auto timer = [&] { return match.match_state() + kStateTimer; };
    const auto mask = [&](uint32_t word) {
        return load<uint32_t>(kPadMasks + multiply_32(kPadMaskEntry, load<uint32_t>(list)) + word);
    };
    const auto stripMode = [&] { return load<int16_t>(match.match_state() + kStateMode) == kModeStrip; };
    const auto stripFlag = [&] {
        return load<int8_t>(load<uint32_t>(context.address + kContextFlags) + kFlagsStripByte) != 0;
    };

    if (load<uint32_t>(kHoldTimer) != 0) store<int32_t>(timer(), kStartFrames);
    call::hud_tick_banner_seconds(load<int32_t>(timer()));

    // A hurry button skips the rest of the current second (once below 9 s left
    // and above 1 s, with a click unless the second has just begun).
    const uint32_t entry = kPadMasks + multiply_32(kPadMaskEntry, load<uint32_t>(list));
    const uint32_t pad = load<uint32_t>(context.address + kContextPad);
    bool hurry = false;
    for (const uint32_t word : kHurryMasks) {
        if ((load<uint32_t>(entry + word) & pad) != 0) {
            hurry = true;
            break;
        }
    }
    if (hurry && !(load<int32_t>(timer()) >= kHurryLimit)) {
        store<uint32_t>(frame[0], match.match_state());
        const int32_t left = load<int32_t>(timer());
        if (left > kFramesPerSecond && !(game_mod(left, kFramesPerSecond) >= kTickMark)) {
            call::snd_play_se_command_2(kHurryEffect);
            const int32_t now = load<int32_t>(timer());
            store<int32_t>(timer(), now - game_mod(now, kFramesPerSecond) + 1);
        }
    }

    if (stripMode() && stripFlag()) call::hud_place_slot_for_mode();

    if ((mask(kConfirmMask) & load<uint32_t>(context.address + kContextPad)) != 0) {
        if (stripMode()) call::hud_reset_gauge_layers();
        call::match_finish_side_game(static_cast<int32_t>(slot));
        call::hud_show_level_meter();
        call::match_slot_is_hold(static_cast<int32_t>(MatchRecord(context).current_slot()));
        leave_screen(context, kRestartMode, kRestartSlot);
        if (static_cast<uint8_t>(static_cast<uint32_t>(call::match_active_side_ready())) != 0) return Leave::Return;
        call::snd_channel_load_sound(kTitleSound, kTitleChannel, kTitleBank);
        return Leave::PlayTitleMusic;
    }

    const int32_t left = load<int32_t>(timer());
    store<int32_t>(timer(), left - 1);
    if (left != 0) return Leave::Return;

    call::hud_show_boxed_message_19376();
    call::hud_show_level_meter();
    if (static_cast<uint32_t>(call::match_slot_timing_ready(static_cast<int32_t>(slot))) != 0) {
        if (stripMode() && stripFlag()) call::hud_reset_gauge_layers();
        leave_screen(context, kContinueMode, kContinueSlot);
        return Leave::Return;
    }

    const MatchRecord current(context);
    const SlotRecord own = current.slot(static_cast<uint32_t>(current.current_slot()));
    if (load<int8_t>(current.address() + 0x0B) == 0 && static_cast<int8_t>(own.counter()) == 0 &&
        load<int8_t>(own.address() + kSlotByte6) == 0) {
        store<uint32_t>(match.match_state() + kStateValue50, kValue50AfterTimeUp);
    }
    call::match_close_side_session(static_cast<int32_t>(MatchRecord(context).current_slot()));
    return Leave::TimeUpPhase;
}

}  // namespace

// match_countdown_screen_step: one frame of the countdown screen.
void countdown_screen_step(ContextPointer context) {
    switch (step_screen(context)) {
        case Leave::Return: return;
        case Leave::PlayTitleMusic: call::snd_play_track.tail(kTitleTrack); return;
        case Leave::TimeUpPhase: call::match_set_play_phase.tail(kTimeUpPhase); return;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C724C, match_countdown_screen_step, game::match::countdown_screen_step)
