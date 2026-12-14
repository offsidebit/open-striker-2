// Scene steps of the model ring and the match intro.
#include <cstring>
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

// The pre-match intro scene (state 10, handler table 0C134724), on the intro record named by the word at 0C2E48F4.
namespace {
constexpr uint32_t kIntroRecord = 0x0C2E48F4;
}

// scene_match_intro_step_counter (context in r14): advances the step. Returns the new counter.
int32_t match_intro_step_counter(ContextPointer context) { return advance_step(context); }

// scene_match_intro_pick_reward (context in r14): resets the screen fade, loads sound 484 on channel 11, plays track
// 32, updates asset slot 22, clears the intro record's byte +7, picks the side's reward and advances the step.
int32_t match_intro_pick_reward(ContextPointer context) {
    constexpr uint32_t kFadeReset = 0x0C08F618;      // screen_fade_reset()
    constexpr uint32_t kPickReward = 0x0C0866A0;     // rating_screen_pick_reward(record)
    call_game(kFadeReset);
    call_game(kLoadSound, 484u, 11u, 4u);
    call_game(kPlayTrack, 32u);
    call_game(kSlotUpdate, 22u);
    store<uint8_t>(load<uint32_t>(kIntroRecord) + 7, 0);
    call_game(kPickReward, load<uint32_t>(kIntroRecord));
    return advance_step(context);
}

// scene_match_intro_screen_call (context in r14): one frame of the intro screen; when it reports the end (non-zero)
// the step advances. Returns 0, or the new step counter.
int32_t match_intro_screen_call(ContextPointer context) {
    constexpr uint32_t kScreenStep = 0x0C085E68;     // match_intro_screen_step(record) -> non-zero when done
    if (call_game<uint32_t>(kScreenStep, load<uint32_t>(kIntroRecord)) == 0) return 0;
    return advance_step(context);
}

// scene_match_intro_start_pairs (context in r14): cue 127, releases asset group 22, sets the match up from the
// intro record's pair entry, shows the stadium board of the record at context +32 with 4 - the record's first byte
// (0 for a byte above 3), reads that record's state bytes, selects slot 2 and sets the step record's word +28 to 45.
// The original's r0 is an incidental value of match_select_slot's tail callee; the scene dispatcher ignores it.
void match_intro_start_pairs(ContextPointer context) {
    constexpr uint32_t kStartPairs = 0x0C086032;     // competition_start_slot_pairs(record)
    constexpr uint32_t kShowBoard = 0x0C0FD0C8;      // stadium_show_board(record, board, flag)
    constexpr uint32_t kReadStateBytes = 0x0C0F94FA; // player_read_state_bytes(record)
    constexpr uint32_t kCtxPlayer = 32, kStepWord = 28, kStepValue = 45;
    GuestFrame frame(8);   // r13 and pr
    call_game(kCue, 127u);
    call_game(kReleaseGroup, 22u);
    call_game(kStartPairs, load<uint32_t>(kIntroRecord));
    const uint8_t kind = load<uint8_t>(load<uint32_t>(kIntroRecord));
    const uint32_t board = kind <= 3 ? 4u - kind : 0u;
    call_game(kShowBoard, load<uint32_t>(context.address + kCtxPlayer), board, 0u);
    call_game(kReadStateBytes, load<uint32_t>(context.address + kCtxPlayer));
    call_game(kSelectSlot, 2u);
    store<uint32_t>(load<uint32_t>(context.address + kCtxRecord) + kStepWord, kStepValue);
}

// The rating screen scene (state 11, handler table 0C134734). The asset group of the screen is the word of table
// 0C134744 at the label set byte 0C2DB4B4.
namespace {
constexpr uint32_t kRatingGroups = 0x0C134744, kLabelSet = 0x0C2DB4B4;
constexpr uint32_t kRatingPending = 0x0C345FA6;   // u8: the memory card still has to be synced
uint32_t rating_group() { return load<uint32_t>(kRatingGroups + (static_cast<uint32_t>(load<uint8_t>(kLabelSet)) << 2)); }
}

// scene_rating_screen_counter_bump (context in r14): advances the step. Returns the new counter.
int32_t rating_screen_counter_bump(ContextPointer context) { return advance_step(context); }

// scene_rating_screen_fade_play (context in r14): resets the screen fade, updates the screen's asset slot, clears the
// intro record's byte +7, loads sound 494 on channel 11 and 513 on channel 10, plays track 42 and advances the step.
int32_t rating_screen_fade_play(ContextPointer context) {
    constexpr uint32_t kFadeReset = 0x0C08F618;   // screen_fade_reset()
    call_game(kFadeReset);
    call_game(kSlotUpdate, rating_group());
    store<uint8_t>(load<uint32_t>(kIntroRecord) + 7, 0);
    call_game(kLoadSound, 494u, 11u, 4u);
    call_game(kLoadSound, 513u, 10u, 32u);
    call_game(kPlayTrack, 42u);
    return advance_step(context);
}

// scene_rating_screen_draw_step (context in r14): draws the rating screen; when it reports the end (non-zero) the
// step advances, the card sync becomes pending and the screen's asset group is released (a tail call). Else 0.
uint32_t rating_screen_draw_step(ContextPointer context) {
    constexpr uint32_t kDraw = 0x0C086176;   // rating_screen_draw(record) -> non-zero when closed
    if (call_game<uint32_t>(kDraw, load<uint32_t>(kIntroRecord)) == 0) return 0;
    advance_step(context);
    store<uint8_t>(kRatingPending, 1);
    return tail_call_game<uint32_t>(kReleaseGroup, rating_group());
}

// scene_rating_screen_release: while the card sync is pending, runs a step of it (mode 8) and clears the flag when
// it reports done; returns that result. Then: releases the scene's asset handles, updates asset slot 25, releases
// sound channel 10, sets the word 0C2DCEBC to 1 and goes to phase 7 (a tail call).
uint32_t rating_screen_release() {
    constexpr uint32_t kCardSync = 0x0C11E920;        // vmu_card_sync_step(mode) -> non-zero when done
    constexpr uint32_t kReleaseHandles = 0x0C0A85F0;  // asset_release_scene_handles()
    constexpr uint32_t kChannelRelease = 0x0C124834;  // snd_channel_release(channel)
    constexpr uint32_t kReturnFlag = 0x0C2DCEBC;
    if (load<uint8_t>(kRatingPending) != 0) {
        const uint32_t done = call_game<uint32_t>(kCardSync, 8u);
        if (done != 0) store<uint8_t>(kRatingPending, 0);
        return done;
    }
    call_game(kReleaseHandles);
    call_game(kSlotUpdate, 25u);
    call_game(kChannelRelease, 10u);
    store<uint32_t>(kReturnFlag, 1);
    return tail_call_game<uint32_t>(kSetPhase, 7u);
}

// The scene after the match (handler table 0C134714). The last handler that runs here, the card sync, is the same
// pattern as the rating screen's release.

// scene_match_post_counter_bump (context in r14): advances the step. Returns the new counter.
int32_t match_post_counter_bump(ContextPointer context) { return advance_step(context); }

// scene_match_intro_fade_play (context in r14): resets the screen fade, loads sound 493 on channel 11, plays track
// 41, updates the asset slot of the step record's mode (s16 +8: 1 and 12 -> 58, 3 -> 57, else 56), clears the
// session's byte +13, sets its halfword +10 to 1500 and advances the step. Returns the new counter.
int32_t match_post_fade_play(ContextPointer context) {
    constexpr uint32_t kFadeReset = 0x0C08F618;   // screen_fade_reset()
    constexpr uint32_t kSession = 0x0C2DA628;
    call_game(kFadeReset);
    call_game(kLoadSound, 493u, 11u, 4u);
    call_game(kPlayTrack, 41u);
    const int16_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxRecord) + kStepMode);
    const uint32_t slot = (mode == 1 || mode == 12) ? 58u : mode == 3 ? 57u : 56u;
    call_game(kSlotUpdate, slot);
    store<uint8_t>(load<uint32_t>(kSession) + 13, 0);
    store<uint16_t>(load<uint32_t>(kSession) + 10, 1500);
    return advance_step(context);
}

// scene_match_intro_vmu_sync: while the card sync is pending, runs a step of it (mode 2) and clears the flag when it
// reports done; returns that result. Then: updates asset slot 25, sets the word 0C2DCEBC to 1 and goes to phase 7
// (a tail call).
uint32_t match_post_vmu_sync() {
    constexpr uint32_t kCardSync = 0x0C11E920;   // vmu_card_sync_step(mode) -> non-zero when done
    constexpr uint32_t kReturnFlag = 0x0C2DCEBC;
    if (load<uint8_t>(kRatingPending) != 0) {
        const uint32_t done = call_game<uint32_t>(kCardSync, 2u);
        if (done != 0) store<uint8_t>(kRatingPending, 0);
        return done;
    }
    call_game(kSlotUpdate, 25u);
    store<uint32_t>(kReturnFlag, 1);
    return tail_call_game<uint32_t>(kSetPhase, 7u);
}

// scene_match_intro_panels (context in r14): the panel screen after the match. Clears the layer flags, places the
// panel cells (layer 4) and draws sprite 17856 at (-8, -8) scaled (82, 62) with alpha = session byte +13 / 20. While
// the session timer (s16 +10, counted down from 1500) has run less than 52 frames, twelve copies of sprite 19520 fly
// in from the screen centre: four corners (x side -1/+1 by column parity, y side -1/+1 by row) times three trails
// 6 frames apart, each at progress p = clamp((timer + trail - 1460) / 40, 0, 1), scale 1 + 5p, alpha 1, 2/3, 1/3;
// sound 91 plays at 20 frames. After that sprite 19520 is drawn once at (172, 212). Then, with the fade (byte +13)
// at 0: past 80 frames the pad button of the current option (the context's word +68, bit 2 or bit 17 by the option
// byte +10 of the record at +12, or option 2 when the session's byte +2 is over 1) plays sound 289 and starts the
// fade; otherwise the timer counts down and starts the fade when it goes negative. With the fade running it counts up;
// past 21 the music fades out (cue 127), the stage's asset group (58, 57 or 56 by the step mode) is released, the
// step advances and the card sync is flagged. The dispatcher ignores r0, so nothing is returned.
void match_post_intro_panels(ContextPointer context) {
    constexpr uint32_t kSession = 0x0C2DA628;
    constexpr uint32_t kSessionCount = 2, kSessionTimer = 10, kSessionFade = 13;
    constexpr uint32_t kClearFlagsAll = 0x0C122CC0;   // sprite_layer_clear_flags_all()
    constexpr uint32_t kPlaceCells = 0x0C0ECB9C;      // hud_place_panel_cells(layer)
    constexpr uint32_t kDrawAlpha = 0x0C0ECE54;       // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kDrawUnit = 0x0C0ED110;        // hud_draw_unit_sprite(asset, x, y, z)
    constexpr uint32_t kPlaySe3 = 0x0C116052, kPlaySe2 = 0x0C11603E;
    constexpr uint32_t kBackdrop = 17856, kPanel = 19520;
    constexpr int32_t kTimerStart = 1500;
    const auto bits = [](uint32_t word) {
        float value;
        std::memcpy(&value, &word, sizeof value);
        return value;
    };
    const float backdropZ = bits(0x3B016EFE), panelZ = bits(0x3B026AA8);

    const GuestFrame frame(56);   // r13..r8, fr15..fr12, pr and 12 bytes of locals
    int32_t option = load<int8_t>(load<uint32_t>(context.address + 12) + 10);
    if (load<int8_t>(load<uint32_t>(kSession) + kSessionCount) > 1) option = 2;
    store<int32_t>(frame[8], option);
    call_game(kClearFlagsAll);
    call_game(kPlaceCells, 4u);
    const float fade = static_cast<float>(load<int8_t>(load<uint32_t>(kSession) + kSessionFade)) / 20.0f;
    call_game(kDrawAlpha, kBackdrop, -8.0f, -8.0f, 82.0f, 62.0f, backdropZ, fade);

    const auto elapsed = [&] { return kTimerStart - load<int16_t>(load<uint32_t>(kSession) + kSessionTimer); };
    if (elapsed() >= 52) {
        call_game(kDrawUnit, kPanel, 172.0f, 212.0f, panelZ);
    } else {
        if (elapsed() == 20) call_game(kPlaySe3, 91u);
        for (int32_t corner = 0; corner < 4; ++corner) {
            const float rowSide = static_cast<float>(corner / 2 * 2 - 1);
            const float columnSide = static_cast<float>((corner % 2 != 0 ? 1 : 0) * 2 - 1);
            store<float>(frame[0], rowSide);
            store<float>(frame[4], columnSide);
            int32_t weight = 3;
            for (int32_t trail = 0; trail < 18; trail += 6, --weight) {
                const int32_t t = load<int16_t>(load<uint32_t>(kSession) + kSessionTimer) + trail - 1460;
                float progress = static_cast<float>(t) / 40.0f;
                const float alpha = static_cast<float>(weight) / 3.0f;
                if (0.0f > progress) progress = 0.0f;
                if (progress > 1.0f) progress = 1.0f;
                const float scale = 5.0f * progress + 1.0f;
                const float y = rowSide * progress * 480.0f - scale * 28.0f + 240.0f;
                const float x = columnSide * progress * 640.0f - scale * 148.0f + 320.0f;
                call_game(kDrawAlpha, kPanel, x, y, scale, scale, alpha * panelZ, alpha);
            }
        }
    }

    const uint32_t session = load<uint32_t>(kSession);
    if (load<int8_t>(session + kSessionFade) == 0) {
        bool pressed = false;
        if (kTimerStart - load<int16_t>(session + kSessionTimer) > 80) {
            const uint32_t next = static_cast<uint32_t>(load<int32_t>(frame[8]) + 1);
            const uint32_t buttons = ((next & 1) << 2) | ((next & 2) << 17);
            pressed = (load<uint32_t>(context.address + 68) & buttons) != 0;
        }
        bool startFade;
        if (pressed) {
            call_game(kPlaySe2, 289u);
            startFade = true;
        } else {
            store<int16_t>(session + kSessionTimer, static_cast<int16_t>(load<int16_t>(session + kSessionTimer) - 1));
            startFade = load<int16_t>(load<uint32_t>(kSession) + kSessionTimer) < 0;
        }
        if (startFade) store<uint8_t>(load<uint32_t>(kSession) + kSessionFade, 1);
        return;
    }
    store<uint8_t>(session + kSessionFade, static_cast<uint8_t>(load<uint8_t>(session + kSessionFade) + 1));
    if (load<int8_t>(load<uint32_t>(kSession) + kSessionFade) <= 21) return;
    call_game(kCue, 127u);
    const int16_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxRecord) + kStepMode);
    call_game(kReleaseGroup, (mode == 1 || mode == 12) ? 58u : mode == 3 ? 57u : 56u);
    advance_step(context);
    store<uint8_t>(kRatingPending, 1);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0988AC, scene_model_ring_reset_all, game::competition::model_ring_reset_all)
VS2_GAME_FUNCTION(0x0C0988E0, scene_model_ring_select_call, game::competition::model_ring_select_call)
VS2_GAME_FUNCTION(0x0C0995F6, scene_match_intro_release, game::competition::match_intro_release)
VS2_GAME_FUNCTION(0x0C0988FC, scene_model_ring_release_slots, game::competition::model_ring_release_slots)
VS2_GAME_FUNCTION(0x0C0989E2, scene_bracket_release_and_reset, game::competition::bracket_release_and_reset)
VS2_GAME_FUNCTION(0x0C09A53C, scene_match_intro_step_counter, game::competition::match_intro_step_counter)
VS2_GAME_FUNCTION(0x0C09A546, scene_match_intro_pick_reward, game::competition::match_intro_pick_reward)
VS2_GAME_FUNCTION(0x0C09A57E, scene_match_intro_screen_call, game::competition::match_intro_screen_call)
VS2_GAME_FUNCTION(0x0C09A59A, scene_match_intro_start_pairs, game::competition::match_intro_start_pairs)
VS2_GAME_FUNCTION(0x0C09A612, scene_rating_screen_counter_bump, game::competition::rating_screen_counter_bump)
VS2_GAME_FUNCTION(0x0C09A660, scene_rating_screen_fade_play, game::competition::rating_screen_fade_play)
VS2_GAME_FUNCTION(0x0C09A6A6, scene_rating_screen_draw_step, game::competition::rating_screen_draw_step)
VS2_GAME_FUNCTION(0x0C09A6DA, scene_rating_screen_release, game::competition::rating_screen_release)
VS2_GAME_FUNCTION(0x0C09A188, scene_match_post_counter_bump, game::competition::match_post_counter_bump)
VS2_GAME_FUNCTION(0x0C09A1D0, scene_match_intro_fade_play, game::competition::match_post_fade_play)
VS2_GAME_FUNCTION(0x0C09A4D0, scene_match_intro_vmu_sync, game::competition::match_post_vmu_sync)
VS2_GAME_FUNCTION(0x0C09A22E, scene_match_intro_panels, game::competition::match_post_intro_panels)
