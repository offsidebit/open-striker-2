// Small match routines around the match state (the controller's +0x34):
// a scene countdown, a countdown record with a warning sound, a record reset,
// an event-timing pick and the reset of the global event block 0C2E1F84.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlaySoundEffect = 0x0C11603E;  // snd_play_se_command_2(effect)
constexpr uint32_t kCheckPosition = 0x0C093D24;    // match_check_pos_cond()

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

constexpr uint32_t kStateMode = 0x04;              // s16 of the match state
constexpr int16_t kMainMode = 3;

}  // namespace

// match_timed_scene_step: one frame of a timed scene on the match state's +0x1C
// counter: caches the slot states (unless the stub-owned flag says not to),
// resets the camera, draws the meter while more than 10 frames are left and
// builds packets (2, 10) at 10. When the counter runs out the asset group 27
// is released, slot index 2 chosen and the counter restarted at 45.
void timed_scene_step(ContextPointer context) {
    constexpr uint32_t kNoopFlag = 0x0C116BB0;         // match_scene_step_hook_noop(&flag)
    constexpr uint32_t kCacheSlotStates = 0x0C0AC798;  // match_cache_slot_states()
    constexpr uint32_t kCameraReset = 0x0C08E836;      // camera_reset_defaults()
    constexpr uint32_t kDrawMeter = 0x0C108FE2;        // hud_draw_tournament_bracket(record, frames)
    constexpr uint32_t kMeterValue = 0x0C2E4B74;
    constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;   // screen_fade_start(flags, frames)
    constexpr uint32_t kThunk122cc0 = 0x0C0E9070;      // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kReleaseGroup = 0x0C0EC45C;     // asset_group_release_all(group)
    constexpr uint32_t kSetSlotIndex = 0x0C09A972;     // match_select_slot(index)
    constexpr uint32_t kCounter = 0x1C;
    constexpr int32_t kMeterFrames = 10, kRestart = 45;
    GuestFrame frame(8);    // pr and the flag
    const uint32_t flag = frame[0];
    store<uint32_t>(flag, 0);
    call_game(kNoopFlag, flag);
    if (load<uint32_t>(flag) != 1) call_game(kCacheSlotStates);
    call_game(kCameraReset);
    if (load<int32_t>(match_state(context) + kCounter) > kMeterFrames) {
        call_game(kDrawMeter, load<uint32_t>(kMeterValue), 0);
    }
    if (load<int32_t>(match_state(context) + kCounter) == kMeterFrames) call_game(kScreenFadeStart, 2, 10);
    const uint32_t counter = match_state(context) + kCounter;
    const int32_t left = load<int32_t>(counter);
    store<int32_t>(counter, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left != 0) return;
    call_game(kThunk122cc0);
    call_game(kReleaseGroup, 27);
    call_game(kSetSlotIndex, 2);
    store<int32_t>(match_state(context) + kCounter, kRestart);
}

// match_raise_counter: in the main mode, raises the record's counter (+0x20) to
// `value`. When the counter was zero (or the phase is 1) it plays effect 327
// and always takes the value; otherwise only a larger value is taken. Its
// result is what the original leaves in r0 - the mode word outside the main
// mode, the effect's result after playing it, else the phase word - which
// match_set_all_players_state passes on to its callers.
int32_t raise_counter(ContextPointer context, uint32_t record, int32_t value) {
    constexpr uint32_t kCounter = 0x20, kPhase = 0x10;
    constexpr uint32_t kEffect = 327;
    GuestFrame frame(12);    // r13, pr and the value
    const int32_t mode = load<int16_t>(match_state(context) + kStateMode);
    if (mode != kMainMode) return mode;
    int32_t result = mode;
    if (load<uint32_t>(record + kCounter) != 0) {
        result = load<int16_t>(match_state(context) + kPhase);
        if (result != 1) {
            if (load<int32_t>(record + kCounter) >= value) return result;
            store<int32_t>(record + kCounter, value);
            return result;
        }
    }
    result = call_game<int32_t>(kPlaySoundEffect, kEffect);
    store<int32_t>(record + kCounter, value);
    return result;
}

// match_reset_record_block: clears the record's first word after the position check and
// (outside scene 0 of the main mode) sound cue 8, points 0C2E2060 at the
// block 0C2E2038 and resets that block (0C094904).
void reset_record(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSoundCue8 = 0x0C115F4A;        // snd_cue_cmd_8()
    constexpr uint32_t kResetBlock = 0x0C094904;       // 0C094904(block)
    constexpr uint32_t kBlockPointer = 0x0C2E2060, kBlock = 0x0C2E2038;
    constexpr uint32_t kScene = 0x06;
    {
        GuestFrame frame(8);    // pr and the record
        call_game(kCheckPosition);
        const uint32_t state = match_state(context);
        if (load<int16_t>(state + kStateMode) != kMainMode || load<int16_t>(state + kScene) != 0) {
            call_game(kSoundCue8);
        }
        store<uint32_t>(record, 0);
        store<uint32_t>(kBlockPointer, kBlock);
    }
    tail_call_game(kResetBlock, kBlock);
}

// match_pick_event_delay: sets the record's delay (+20) from the id of its current
// entry (12-byte entries from +36, indexed by +28; the id is the word at +4):
// 200 for id 316, 90 or 72 for id 427 (by the entry's first byte being 3),
// 100 for id 390 and 0 otherwise. The id is then played as a sound effect
// unless it is 0.
void pick_event_delay(uint32_t record) {
    constexpr uint32_t kEntries = 36, kIndex = 28, kDelay = 20, kEntrySize = 12, kEntryId = 4;
    constexpr int32_t kIdLong = 316, kIdTyped = 427, kIdShort = 390;
    constexpr uint8_t kTypeThree = 3;
    const auto entry = [record] {
        return load<uint32_t>(record + kEntries) + kEntrySize * load<uint32_t>(record + kIndex);
    };
    const int32_t id = load<int32_t>(entry() + kEntryId);
    int32_t delay;
    switch (id) {
        case kIdLong: delay = 200; break;
        case kIdTyped: delay = load<uint8_t>(entry()) == kTypeThree ? 90 : 72; break;
        case kIdShort: delay = 100; break;
        default: delay = 0; break;
    }
    store<int32_t>(record + kDelay, delay);
    if (id != 0) tail_call_game(kPlaySoundEffect, id);
}

// match_kicker_code: 6 when `player` is the match record's current kicker (byte
// +35) and the context's +8 record's word +176 is 9 modulo 11 (the game's
// float remainder), otherwise -1.
int32_t kicker_code(ContextPointer context, uint32_t player) {
    constexpr uint32_t kModeRecord = 0x08, kKickWord = 176, kKicker = 35;
    constexpr int32_t kModulus = 11, kKickState = 10;
    GuestFrame frame(4);    // pr
    const int32_t kickWord = load<int32_t>(load<uint32_t>(context.address + kModeRecord) + kKickWord);
    const int32_t state = game_mod(kickWord, kModulus) + 1;
    if ((player & 0xFF) != load<uint8_t>(MatchRecord(context).address() + kKicker)) return -1;
    return state == kKickState ? 6 : -1;
}

// match_begin_pressed_team_events: starts the team event (match_begin_side_turn) for each side whose
// pressed flag (0C25B768 + 4 * side) is 1.
void begin_pressed_team_events() {
    constexpr uint32_t kPressed = 0x0C25B768;
    constexpr uint32_t kTeamEventBegin = 0x0C0ABD80;   // match_begin_side_turn(side)
    GuestFrame frame(20);    // r13, r12, r11, r10 and pr
    for (uint32_t side = 0; side < 2; ++side) {
        if (load<int32_t>(kPressed + 4 * side) == 1) call_game(kTeamEventBegin, side);
    }
}

namespace {

constexpr uint32_t kReleaseGroup = 0x0C0EC45C;     // asset_group_release_all(group)
constexpr uint32_t kHudReset = 0x0C09A9AA;         // hud_reset_banners()
constexpr uint32_t kStadiumGroups = 0x0C165254;    // asset group per stadium
constexpr uint32_t kStadium = 0x0C2DCEB8;          // u32

void release_stadium_group() {
    call_game(kReleaseGroup, load<uint32_t>(kStadiumGroups + 4 * load<uint32_t>(kStadium)));
}

}  // namespace

// match_undo_setup: resets the match setup: the position table, the AI slots,
// camera_reset_for_display_block and the flag triplet; unless this is scene 5 of mode 1 it
// issues sound cue 63, releases sound channels 11..1 and plays sound 507 on
// channel 10; in the main mode it releases asset group 10 and resets the HUD.
// Finally the stadium's asset group is released and the setup flags
// (0C29DD18 and the match state's +76) cleared.
void undo_match_setup(ContextPointer context) {
    constexpr uint32_t kInitPositions = 0x0C090F8C;    // rand_init_pos_table_thunk()
    constexpr uint32_t kInitAiSlots = 0x0C08F016;      // ai_init_slots_thunk()
    constexpr uint32_t kSetup92f84 = 0x0C092F84;       // camera_reset_for_display_block()
    constexpr uint32_t kClearFlags = 0x0C0955A4;       // util_clear_flag_triplet_thunk()
    constexpr uint32_t kSoundCue = 0x0C115F88;         // snd_cue_cmd_12(cue)
    constexpr uint32_t kReleaseChannel = 0x0C124834;   // snd_channel_release(channel)
    constexpr uint32_t kAssignChannel = 0x0C1246BC;    // snd_channel_load_sound(sound, channel, mode)
    constexpr uint32_t kSetupFlag = 0x0C29DD18, kStateSetup = 76;
    GuestFrame frame(12);    // r13, r12 and pr
    call_game(kInitPositions);
    call_game(kInitAiSlots);
    call_game(kSetup92f84);
    call_game(kClearFlags);
    const uint32_t state = match_state(context);
    if (!(load<int16_t>(state + kStateMode) == 1 && load<int16_t>(state + 0x06) == 5)) {
        call_game(kSoundCue, 63);
        for (int32_t channel = 11; channel > 0; --channel) call_game(kReleaseChannel, channel);
        call_game(kAssignChannel, 507, 10, 32);
    }
    if (load<int16_t>(match_state(context) + kStateMode) == kMainMode) {
        call_game(kReleaseGroup, 10);
        call_game(kHudReset);
    }
    release_stadium_group();
    store<uint32_t>(kSetupFlag, 0);
    store<uint32_t>(match_state(context) + kStateSetup, 0);
}

// match_enter_attract_scene: enters attract scene 6 for 1800 frames in phase 1: resets the
// event block (and the match setup when it was made), places slots 2 and 3,
// releases the attract asset slots and groups (0, 14, 23, the group the u16
// table 0C193040 gives for the byte at 0C2DB4B4, 1 and the stadium's) and
// resets the HUD.
void enter_title_scene(ContextPointer context) {
    constexpr uint32_t kSetPhase = 0x0C0A4A48;         // match_set_phase(phase)
    constexpr uint32_t kScreenFadeReset = 0x0C08F618;   // screen_fade_reset()
    constexpr uint32_t kMatchSetup = 0x0C097610;       // match_undo_setup()
    constexpr uint32_t kThunk122cc0 = 0x0C0E9070;      // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kSlotPosition = 0x0C0EC1DC;     // gfx_set_slot_position(slot, x, y)
    constexpr uint32_t kNoop116c44 = 0x0C116C44;       // scene_fade_hook_noop(a, b, c)
    constexpr uint32_t kNoop116be4 = 0x0C116BE4;       // hud_panel_slots_hook_noop(a, b, c, d, e (on the stack))
    constexpr uint32_t kReleaseSlot = 0x0C0EC2D2;      // asset_release_slot(slot)
    constexpr uint32_t kSavedScene = 0x0C25B764;
    constexpr uint32_t kGroupTable = 0x0C193040, kGroupSelector = 0x0C2DB4B4;    // u16 per value; u8 value
    constexpr int16_t kTitleScene = 6;
    constexpr int32_t kTitleFrames = 1800;
    {
        GuestFrame frame(8);    // r13 and pr
        call_game(kSetPhase, 1);
        store<int16_t>(match_state(context) + 0x06, kTitleScene);
        store<int8_t>(kSavedScene, kTitleScene);
        store<int32_t>(match_state(context) + 0x18, kTitleFrames);
        call_game(kScreenFadeReset);
        if (load<uint32_t>(match_state(context) + 76) != 0) call_game(kMatchSetup);
        call_game(kThunk122cc0);
        call_game(kSlotPosition, 2, 0, 0);
        call_game(kSlotPosition, 3, 0, 0);
        call_game(kNoop116c44, 12288, 768, 0);
        {
            GuestFrame stackArgument(4);
            store<uint32_t>(stackArgument[0], 1);
            call_game(kNoop116be4, 0, 8, 31, 20);
        }
        call_game(kReleaseSlot, 2);
        call_game(kReleaseGroup, 0);
        call_game(kReleaseSlot, 4);
        call_game(kReleaseGroup, 14);
        call_game(kReleaseGroup, 23);
        const uint32_t selector = load<uint8_t>(kGroupSelector);
        call_game(kReleaseGroup, static_cast<uint32_t>(load<uint16_t>(kGroupTable + 2 * selector)));
        call_game(kReleaseGroup, 1);
        release_stadium_group();
    }
    tail_call_game(kHudReset);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C097D3C, match_timed_scene_step, game::match::timed_scene_step)
VS2_GAME_FUNCTION(0x0C094474, match_raise_counter, game::match::raise_counter)
VS2_GAME_FUNCTION(0x0C093E5A, match_reset_record_block, game::match::reset_record)
VS2_GAME_FUNCTION(0x0C094D26, match_pick_event_delay, game::match::pick_event_delay)
VS2_GAME_FUNCTION(0x0C0BB3DE, match_kicker_code, game::match::kicker_code)
VS2_GAME_FUNCTION(0x0C0A8430, match_begin_pressed_team_events, game::match::begin_pressed_team_events)
VS2_GAME_FUNCTION(0x0C097610, match_undo_setup, game::match::undo_match_setup)
VS2_GAME_FUNCTION(0x0C0A8500, match_enter_attract_scene, game::match::enter_title_scene)
