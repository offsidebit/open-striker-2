// Scene steps of the model ring and the match intro.
#include "abi.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kOptionRecord = 0x0C2D8C18;   // word: the option record of the scene
constexpr uint32_t kCtxRecord = 52;              // context word: the scene's step record
constexpr uint32_t kCtxStep = 52;
constexpr uint32_t kStepCounter = 14;            // s16 in the step record
constexpr uint32_t kStepMode = 8;                // s16 in the step record
constexpr uint32_t kSlotUpdate = 0x0C0EC33C;     // asset_slot_update(slot)

constexpr uint32_t kReleaseGroup = 0x0C0EC45C;      // asset_group_release_all(group)
constexpr uint32_t kResetVars = 0x0C11904C;         // match_reset_vars(flag)
constexpr uint32_t kSelectSlot = 0x0C09A972;        // match_select_slot(slot)
constexpr uint32_t kCue = 0x0C115F88;               // snd_cue_cmd_12(volume)
constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase)
constexpr uint32_t kLoadSound = 0x0C1246BC;         // snd_channel_load_sound(sound, channel, kind)
constexpr uint32_t kPlayTrack = 0x0C115FE4;         // snd_play_track(track)
constexpr uint32_t kStage = 0x0C349F2A;             // u8: the current stage
constexpr uint32_t kStageGroups = 0x0C1A191C;       // u8 per stage: its asset group
constexpr uint32_t kMenuWord = 0x0C29DD20, kMenuFlag = 0x0C29DD24, kCursorRow = 0x0C2DB4A0;
constexpr uint32_t kMenuHalf = 0x0C2D82B0;

void release_stage_group() {
    call_game(kReleaseGroup, static_cast<uint32_t>(load<uint8_t>(kStageGroups + load<uint8_t>(kStage))));
}

// One more on the step record's counter; returns the new value (the original's r0, from a sign-extending mov.w).
int32_t advance_step(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + kCtxRecord);
    const int32_t value = load<int16_t>(record + kStepCounter) + 1;
    store<uint16_t>(record + kStepCounter, static_cast<uint16_t>(value));
    return value;
}

}  // namespace

// scene_model_ring_reset_all (context in r14): clears the sprite layers' flags, the six slots and the scene's asset
// handles, reloads the fixed hud entry, updates asset slot 24, resets the option record, and advances the step.
int32_t model_ring_reset_all(ContextPointer context) {
    constexpr uint32_t kClearLayerFlags = 0x0C0E9070;   // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kInitSixSlots = 0x0C0EC0FC;      // util_init_six_slots()
    constexpr uint32_t kReleaseHandles = 0x0C0A85F0;    // asset_release_scene_handles()
    constexpr uint32_t kLoadFixedEntry = 0x0C11697E;    // hud_load_fixed_entry()
    constexpr uint32_t kResetOption = 0x0C084ACC;       // ai_reset_option_record(record)
    constexpr uint32_t kSlotRing = 24;
    call_game(kClearLayerFlags);
    call_game(kInitSixSlots);
    call_game(kReleaseHandles);
    call_game(kLoadFixedEntry);
    call_game(kSlotUpdate, kSlotRing);
    call_game(kResetOption, load<uint32_t>(kOptionRecord));
    return advance_step(context);
}

// scene_model_ring_select_call (context in r14): one step of the ring selection on the option record; when it
// reports a choice (non-zero) the scene step advances. Returns 0, or the new step counter.
int32_t model_ring_select_call(ContextPointer context) {
    constexpr uint32_t kSelectStep = 0x0C085090;   // model_ring_select_step(record) -> non-zero when chosen
    if (call_game<uint32_t>(kSelectStep, load<uint32_t>(kOptionRecord)) == 0) return 0;
    return advance_step(context);
}

// scene_match_intro_release (context in r14): runs a frame of the VMU screen (mode 1) and acts on its result.
//   4: releases the asset group of the current stage, resets the match variables, decodes the bitfield row of the
//      saved settings, sets the step mode to 12 and selects slot 6 (a tail call).
//   3: cue 127, resets the match variables, releases the stage's asset group, updates asset slot 25, phase 10,
//      clears the menu state, loads sound 480 on channel 11 and plays track 28 (a tail call).
//   anything else: returns it.
// The common back-out of the VMU screens (result 3): cue 127, resets the match variables, releases the stage's asset
// group, updates asset slot 25, phase 10, clears the menu state, loads sound 480 on channel 11 and plays track 28
// (a tail call).
static uint32_t back_out_to_menu() {
    call_game(kCue, 127u);
    call_game(kResetVars, 0u);
    release_stage_group();
    call_game(kSlotUpdate, 25u);
    call_game(kSetPhase, 10u);
    store<uint32_t>(kMenuWord, 0);
    store<uint8_t>(kMenuFlag, 0);
    store<uint8_t>(kCursorRow, 0);
    store<uint8_t>(kCursorRow + 1, 0);
    store<uint16_t>(kMenuHalf, 0);
    call_game(kLoadSound, 480u, 11u, 4u);
    return tail_call_game<uint32_t>(kPlayTrack, 28u);
}

uint32_t match_intro_release(ContextPointer context) {
    constexpr uint32_t kVmuScreenFrame = 0x0C120350;    // vmu_screen_frame(mode) -> status
    constexpr uint32_t kDecodeRow = 0x0C08BE68;         // hud_decode_signed_bitfield_row(row, bits)
    constexpr uint32_t kSettingsRow = 0x0C2DB3D8, kSettingsBits = 0x0C2DB094;
    const uint32_t status = call_game<uint32_t>(kVmuScreenFrame, 1u);
    if (status == 4) {
        release_stage_group();
        call_game(kResetVars, 0u);
        call_game(kDecodeRow, load<uint32_t>(kSettingsRow), load<uint32_t>(kSettingsBits));
        store<uint16_t>(load<uint32_t>(context.address + kCtxRecord) + kStepMode, 12);
        return tail_call_game<uint32_t>(kSelectSlot, 6u);
    }
    if (status == 3) return back_out_to_menu();
    return status;
}

// scene_bracket_release_and_reset (context in r14): runs a step of the VMU file screen (mode 1) and acts on its result.
//   4: releases the stage's asset group, resets the match variables, restores the session record from the packed
//      record at 0C2DAFA0, clears the options' byte +10 when the session's byte +2 is above 1, and selects slot 8
//      (a tail call).
//   3: the back-out of back_out_to_menu.
//   anything else: returns it.
uint32_t bracket_release_and_reset(ContextPointer context) {
    constexpr uint32_t kVmuFileStep = 0x0C1202AE;       // vmu_file_screen_entry_step(mode) -> status
    constexpr uint32_t kSessionUnpack = 0x0C0837D0;     // session_unpack(packed, context)
    constexpr uint32_t kPackedSession = 0x0C2DAFA0, kSession = 0x0C2DA628;
    constexpr uint32_t kCtxOptions = 12, kOptionsByte = 10, kSessionCount = 2;
    const uint32_t status = call_game<uint32_t>(kVmuFileStep, 1u);
    if (status == 4) {
        release_stage_group();
        call_game(kResetVars, 0u);
        call_game(kSessionUnpack, load<uint32_t>(kPackedSession));
        if (load<int8_t>(load<uint32_t>(kSession) + kSessionCount) > 1)
            store<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsByte, 0);
        return tail_call_game<uint32_t>(kSelectSlot, 8u);
    }
    if (status == 3) return back_out_to_menu();
    return status;
}

// scene_model_ring_release_slots (context in r14): releases the fixed hud entry and asset group 24, sets the
// state byte of the record at context +32 (util_store_byte_if_changed), reads the record's state bytes, selects
// slot 2 and sets the step record's word +28 to 45. The state is the class word (table 0C134658) of the option
// record's current entry, unless the mode mask at context +60 has the bit 8 << (16 * the options' byte +10): then
// 12 when the word at 0C2855CC is set, else 11 for a class of 4 or more and 2 below. The original's r0 is an incidental value of match_select_slot's tail
// callee; the scene dispatcher (scene_state_dispatch.cpp) ignores it.
void model_ring_release_slots(ContextPointer context) {
    constexpr uint32_t kReleaseFixedEntry = 0x0C1169E0;   // hud_release_fixed_entry()
    constexpr uint32_t kReleaseGroup = 0x0C0EC45C;        // asset_group_release_all(group)
    constexpr uint32_t kStoreIfChanged = 0x0C0F9532;      // util_store_byte_if_changed(record, value)
    constexpr uint32_t kReadStateBytes = 0x0C0F94FA;      // player_read_state_bytes(record)
    constexpr uint32_t kSelectSlot = 0x0C09A972;          // match_select_slot(slot)
    constexpr uint32_t kClassWords = 0x0C134658;          // word per class
    constexpr uint32_t kOverride = 0x0C2855CC;
    constexpr uint32_t kCtxOptions = 12, kCtxPlayer = 32, kCtxModeMask = 60, kOptionsShift = 10;
    constexpr uint32_t kEntries = 31, kStepWord = 28, kStepValue = 45;
    GuestFrame frame(16);   // r13, r12, r11 and pr
    {
        call_game(kReleaseFixedEntry);
        call_game(kReleaseGroup, 24u);
        const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
        const uint32_t mask = load<uint32_t>(context.address + kCtxModeMask);
        const uint32_t shift = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(options + kOptionsShift))) << 4;
        const uint32_t bit = op_shld(8u, shift);
        const uint32_t option = load<uint32_t>(kOptionRecord);
        const auto class_word = [&] {
            const uint32_t entry = signed_index(load<int8_t>(option));
            const uint32_t cls = signed_index(load<int8_t>(option + kEntries + entry));
            return load<uint32_t>(kClassWords + (cls << 2));
        };
        uint32_t state;
        if ((mask & bit) == 0) {
            state = class_word();
        } else if (load<uint32_t>(kOverride) != 0) {
            state = 12;
        } else {
            state = static_cast<int32_t>(class_word()) >= 4 ? 11 : 2;
        }
        call_game(kStoreIfChanged, load<uint32_t>(context.address + kCtxPlayer), state);
        call_game(kReadStateBytes, load<uint32_t>(context.address + kCtxPlayer));
        call_game(kSelectSlot, 2u);
        store<uint32_t>(load<uint32_t>(context.address + kCtxStep) + kStepWord, kStepValue);
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0988AC, scene_model_ring_reset_all, game::competition::model_ring_reset_all)
VS2_GAME_FUNCTION(0x0C0988E0, scene_model_ring_select_call, game::competition::model_ring_select_call)
VS2_GAME_FUNCTION(0x0C0995F6, scene_match_intro_release, game::competition::match_intro_release)
VS2_GAME_FUNCTION(0x0C0988FC, scene_model_ring_release_slots, game::competition::model_ring_release_slots)
VS2_GAME_FUNCTION(0x0C0989E2, scene_bracket_release_and_reset, game::competition::bracket_release_and_reset)
