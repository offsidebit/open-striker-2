// Handlers of the presentation sub-states run on the match context (the game's "current object"): the
// state record at +0x34 holds the sub-state number (s16 at +14) and a frame countdown (+28); the setup record
// at +12 describes the screen being shown. Each handler counts the timer down and, when it runs out, does its
// one-time work and advances the sub-state.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

class ModeContext : public GuestRecord {
public:
    explicit ModeContext(ContextPointer context) : GuestRecord(context.address) {}
    uint32_t setup() const { return load<uint32_t>(at(12)); }    // the screen's setup record
    uint32_t state() const { return load<uint32_t>(at(52)); }    // the match state record
    uint32_t enabled_mask() const { return load<uint32_t>(at(60)); }
    uint32_t pending_mask() const { return load<uint32_t>(at(68)); }
};

class ModeState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t flag() const { return load<int16_t>(at(8)); }
    int16_t substate() const { return load<int16_t>(at(14)); }
    void set_substate(int16_t v) const { store<int16_t>(at(14), v); }
    int32_t timer() const { return load<int32_t>(at(28)); }
    void set_timer(int32_t v) const { store<int32_t>(at(28), v); }
};

// Counts the state's timer down; true when it was already zero (the timer is then -1).
bool timer_expired(ContextPointer context) {
    const ModeState state(ModeContext(context).state());
    const int32_t timer = state.timer();
    state.set_timer(timer - 1);
    return timer == 0;
}

// Moves to the next sub-state (the state record is looked up again, as the original does).
void advance_substate(ContextPointer context) {
    const ModeState state(ModeContext(context).state());
    state.set_substate(static_cast<int16_t>(state.substate() + 1));
}

void set_timer(ContextPointer context, int32_t frames) { ModeState(ModeContext(context).state()).set_timer(frames); }

constexpr uint32_t kAfterHandler = 0x0C0767FA;     // common routine run after every sub-state handler
constexpr uint32_t kHudRecordPointer = 0x0C2E4B74;
constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(slot, x, y)
constexpr uint32_t kFade = 0x0C116C44;             // scene_fade_hook_noop(a, b, c): an empty stub
constexpr uint32_t kFadeA = 0x3000, kFadeB = 0x300;
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;  // asset_slot_update(entry)
constexpr uint32_t kInitSixSlots = 0x0C0EC0FC;     // util_init_six_slots()

}  // namespace

// Runs the handler of the current sub-state (table at 0C1345E0) and then the common routine 0C0767FA, on the same
// context.
void mode_substate_dispatch(ContextPointer context) {
    constexpr uint32_t kHandlers = 0x0C1345E0;
    {
        GuestFrame frame(4);   // saved pr
        const int32_t substate = ModeState(ModeContext(context).state()).substate();
        call_game(load<uint32_t>(kHandlers + 4 * static_cast<uint32_t>(substate)), context);
    }
    tail_call_game(kAfterHandler, context);
}

// Sub-state 0: hides slots 2 and 3, refreshes the team statistics; at timer 10 reloads the screen's assets (with
// the engine word 0C1AA854 set to -2 meanwhile), otherwise slides the six slots in or out. When the timer runs
// out: sets 0C2855CC when the shown entry (or, in mode 1, either of the two entries) has flag 0x40, updates the
// HUD, plays the announcement 110-114 chosen by the setup's byte +11, waits 300 frames and advances.
void mode_substate_announce(ContextPointer context) {
    constexpr uint32_t kTeamStats = 0x0C0E8BA4;                          // hud_reset_layer_offsets()
    constexpr uint32_t kGetEngineWord = 0x0C1230DA, kSetEngineWord = 0x0C1230E0;
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;                   // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kSlideOut = 0x0C0EC190,
                       kSlideIn = 0x0C0EC144;    // sprite_layers_set_pos_negated(n) / sub_0c0ec144(n)
    constexpr uint32_t kHudReset = 0x0C10874E,
                       kHudUpdate = 0x0C108774;  // hud_reset_slot_4_alias() / sub_0c108774(record)
    constexpr uint32_t kPlayVoice = 0x0C116052;                          // snd_play_se_command_3(id)
    constexpr uint32_t kHighlight = 0x0C2855CC;
    constexpr int32_t kReloadAt = 10, kSlideThreshold = 8;
    constexpr int32_t kEngineWordWhileLoading = -2;
    constexpr uint32_t kAssetEntry = 27, kSlideCount = 8;
    constexpr uint32_t kSetupMode = 8, kSetupShown = 10, kSetupVoice = 11;
    constexpr uint32_t kEntries = 36, kEntryBytes = 36, kEntryFlags = 28, kEntryHighlight = 0x40;
    constexpr uint32_t kVoiceBase = 110, kVoiceCount = 5;
    constexpr int32_t kWaitFrames = 300;
    {
        GuestFrame frame(12);   // saved register, pr and the saved engine word
        call_game(kSetSlotPosition, 2, 0, 0);
        call_game(kSetSlotPosition, 3, 0, 0);
        call_game(kTeamStats);
        const ModeState state(ModeContext(context).state());
        if (state.timer() == kReloadAt) {
            store<uint32_t>(frame[0], call_game<uint32_t>(kGetEngineWord));
            call_game(kSetEngineWord, kEngineWordWhileLoading);
            call_game(kClearSpriteFlags);
            call_game(kInitSixSlots);
            call_game(kAssetSlotUpdate, kAssetEntry);
            call_game(kSetEngineWord, load<uint32_t>(frame[0]));
        } else if (ModeState(ModeContext(context).state()).timer() > kSlideThreshold) {
            call_game(kSlideOut, kSlideCount);
        } else {
            call_game(kSlideIn, kSlideCount);
        }
        if (!timer_expired(context)) return;

        store<uint32_t>(kHighlight, 0);
        const uint8_t mode = load<uint8_t>(ModeContext(context).setup() + kSetupMode);
        if (mode == 0) {
            const uint32_t setup = ModeContext(context).setup();
            const int32_t shown = load<int8_t>(setup + kSetupShown);
            const uint32_t entry = setup + kEntries + static_cast<uint32_t>(shown) * kEntryBytes;
            if (load<uint32_t>(entry + kEntryFlags) & kEntryHighlight) store<uint32_t>(kHighlight, 1);
        } else if (mode == 1) {
            for (uint32_t offset = 0; offset <= kEntryBytes; offset += kEntryBytes) {
                const uint32_t entry = ModeContext(context).setup() + kEntries + offset;
                if (load<uint32_t>(entry + kEntryFlags) & kEntryHighlight) store<uint32_t>(kHighlight, 1);
            }
        }
        call_game(kHudReset);
        call_game(kHudUpdate, load<uint32_t>(kHudRecordPointer));
        const uint8_t voice = load<uint8_t>(ModeContext(context).setup() + kSetupVoice);
        if (voice < kVoiceCount) call_game(kPlayVoice, kVoiceBase + voice);
        set_timer(context, kWaitFrames);
        advance_substate(context);
    }
    tail_call_game(kInitSixSlots);
}

// Sub-state 2: resets the camera and redraws the digit row; when 0C116BB0 (an empty stub) leaves its flag at other
// than 1, also runs the fade stub and the team flag check. When the timer runs out: clears the digit row, waits 45
// frames and advances.
void mode_substate_digit_row(ContextPointer context) {
    constexpr uint32_t kCameraReset = 0x0C08E836;   // camera_reset_defaults()
    constexpr uint32_t kQueryFlag = 0x0C116BB0;     // match_scene_step_hook_noop(&flag): an empty stub
    constexpr uint32_t kDigitRow = 0x0C10931C;      // hud_draw_state_row(record, value)
    constexpr uint32_t kTeamFlags = 0x0C1086EE;     // hud_meter_select_step(record)
    constexpr uint32_t kDigitValue = 0x0C2CB0E8;
    constexpr int32_t kFlagSkip = 1, kWaitFrames = 45;
    GuestFrame frame(12);   // saved register, pr and the flag
    const uint32_t flag = frame[0];
    store<uint32_t>(flag, 0);
    call_game(kCameraReset);
    call_game(kQueryFlag, flag);
    call_game(kDigitRow, load<uint32_t>(kHudRecordPointer), load<uint32_t>(kDigitValue));
    if (load<int32_t>(flag) != kFlagSkip) {
        call_game(kFade, kFadeA, kFadeB, 0);
        call_game(kTeamFlags, load<uint32_t>(kHudRecordPointer));
    }
    if (!timer_expired(context)) return;
    call_game(kDigitRow, load<uint32_t>(kHudRecordPointer), 0);
    set_timer(context, kWaitFrames);
    advance_substate(context);
}

// Player-list sub-state: draws and refreshes the player list of the shown team; when the timer runs out, updates
// it, waits 75 frames (45 when the state's flag +8 is clear) and advances. Then, once the shown team's bit is
// pending in +68 of the context and none of its bits 0x705 are set in +60: plays the jingle, resets the match
// state, starts the team's event, clears the sprites and sound channels and sets up phase 10 with track 28.
void mode_substate_player_list(ContextPointer context) {
    constexpr uint32_t kListRecordPointer = 0x0C2E48E0;
    constexpr uint32_t kDrawList = 0x0C107CEC, kDrawBanner = 0x0C1085D4, kUpdateList = 0x0C107F22;
    constexpr uint32_t kPlaySound = 0x0C11603E, kSoundCue = 0x0C115F88;   // snd_play_se_command_2(id), snd_cue_cmd_12(v)
    constexpr uint32_t kInitMatchState = 0x0C0ABC8A, kTeamEventBegin = 0x0C0ABD80;
    constexpr uint32_t kClearSpriteFlag = 0x0C122C3C;                     // sprite_layer_clear_flag0_all(layer)
    constexpr uint32_t kAssetGroupScan = 0x0C0EC45C;
    constexpr uint32_t kReleaseChannel = 0x0C124834, kAssignChannel = 0x0C1246BC;
    constexpr uint32_t kSetPhase = 0x0C0A4A48, kPlayTrack = 0x0C115FE4;
    constexpr uint32_t kGlobalWord = 0x0C29DD20, kGlobalByte = 0x0C29DD24, kStatsBytes = 0x0C2DB4A0;
    constexpr uint32_t kGlobalHalf = 0x0C2D82B0;
    constexpr uint32_t kSetupShown = 10;
    constexpr uint32_t kPendingBit = 2, kEnabledBits = 0x705, kTeamShift = 4;   // 16 bits a team
    constexpr uint32_t kJingle = 290, kCueValue = 127, kSpriteLayer = 4, kAssetGroup = 26, kAssetEntry = 25;
    constexpr int32_t kChannels = 11;
    constexpr uint32_t kAssignA[] = {512, 9, 32}, kAssignB[] = {480, 11, 4};   // snd_channel_load_sound arguments
    constexpr uint32_t kPhase = 10, kTrack = 28;
    constexpr int32_t kWaitWithFlag = 75, kWaitWithoutFlag = 45;
    {
        GuestFrame frame(12);   // two saved registers and pr
        const int32_t shown = load<int8_t>(ModeContext(context).setup() + kSetupShown);
        call_game(kDrawList, load<uint32_t>(kListRecordPointer));
        call_game(kDrawBanner);
        if (timer_expired(context)) {
            call_game(kUpdateList, load<uint32_t>(kListRecordPointer));
            const bool flagged = ModeState(ModeContext(context).state()).flag() != 0;
            set_timer(context, flagged ? kWaitWithFlag : kWaitWithoutFlag);
            advance_substate(context);
        }
        // The shift is the SH-4 dynamic shift of the team index times 16 (it wraps at 32 bits).
        const uint32_t shift = static_cast<uint32_t>(shown) << kTeamShift;
        if ((ModeContext(context).pending_mask() & op_shld(kPendingBit, shift)) == 0) return;
        if (ModeContext(context).enabled_mask() & op_shld(kEnabledBits, shift)) return;
        call_game(kPlaySound, kJingle);
        call_game(kSoundCue, kCueValue);
        call_game(kInitMatchState);
        call_game(kTeamEventBegin, shown);
        call_game(kClearSpriteFlag, kSpriteLayer);
        call_game(kAssetGroupScan, kAssetGroup);
        call_game(kFade, kFadeA, kFadeB, 0);
        call_game(kAssetSlotUpdate, kAssetEntry);
        for (int32_t channel = kChannels; channel > 0; --channel) call_game(kReleaseChannel, channel);
        call_game(kAssignChannel, kAssignA[0], kAssignA[1], kAssignA[2]);
        call_game(kSetPhase, kPhase);
        store<uint32_t>(kGlobalWord, 0);
        store<uint8_t>(kGlobalByte, 0);
        store<uint8_t>(kStatsBytes, 0);
        store<uint8_t>(kStatsBytes + 1, 0);
        store<uint16_t>(kGlobalHalf, 0);
        call_game(kAssignChannel, kAssignB[0], kAssignB[1], kAssignB[2]);
    }
    tail_call_game(kPlayTrack, kTrack);
}

// Sets the state byte (+9) of entry `entry` of the screen's setup record to `state`, telling the two (empty)
// hooks 0C116BCC and 0C116BC0 about it - the second also whether the state is 18 with the entry's word +32 set.
// Returns `state` (the original leaves it in the result register).
uint32_t mode_set_entry_state(ContextPointer context, uint32_t entry, uint32_t state) {
    constexpr uint32_t kHookBefore = 0x0C116BCC,
                       kHookAfter = 0x0C116BC0;   // mode_entry_state_before_hook_noop / _0c116bc0
    constexpr uint32_t kEntries = 36, kEntryBytes = 36, kEntryState = 9, kEntryWord = 32;
    constexpr uint32_t kStateWatched = 18;
    const auto entry_address = [&] { return ModeContext(context).setup() + kEntries + (entry & 0xFF) * kEntryBytes; };
    {
        GuestFrame frame(16);   // three saved registers and pr
        call_game(kHookBefore, state, entry);
        const bool watched = (state & 0xFF) == kStateWatched && load<uint32_t>(entry_address() + kEntryWord) != 0;
        call_game(kHookAfter, state, entry, static_cast<uint32_t>(watched));
    }
    store<uint8_t>(entry_address() + kEntryState, static_cast<uint8_t>(state));
    return state;
}

// Reloads asset group 13 (with the engine word 0C1AA854 set to -2 meanwhile), sets the graphics pair to (8, 8),
// runs the (empty) hooks 0C116BB4 and 0C116BBC - the latter for 1 unless the statistics byte 0C2DB4B5 is set, and
// for 2 - clears the sprite flags and continues into match_set_phase(0).
void mode_reset_to_phase_0(ContextPointer context) {
    constexpr uint32_t kGetEngineWord = 0x0C1230DA, kSetEngineWord = 0x0C1230E0;
    constexpr int32_t kEngineWordWhileLoading = -2;
    constexpr uint32_t kAssetGroup = 13;
    constexpr uint32_t kSetPair = 0x0C027E40, kPairValue = 8;   // gfx_set_pair(a, b)
    constexpr uint32_t kHookA = 0x0C116BB4, kHookB = 0x0C116BBC;
    constexpr uint32_t kStatsFlag = 0x0C2DB4B5;
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;          // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kSetPhase = 0x0C0A4A48;                  // match_set_phase(phase), on the context
    // The original switches on a constant 1 here; its case 0 is kept for the record.
    constexpr int32_t kVariant = 1;
    {
        GuestFrame frame(12);   // saved register, pr and the saved engine word
        store<uint32_t>(frame[0], call_game<uint32_t>(kGetEngineWord));
        call_game(kSetEngineWord, kEngineWordWhileLoading);
        call_game(kAssetSlotUpdate, kAssetGroup);
        call_game(kSetEngineWord, load<uint32_t>(frame[0]));
        call_game(kSetPair, kPairValue, kPairValue);
        call_game(kHookA);
        if (kVariant == 0) {
            if (load<uint8_t>(kStatsFlag) == 0) call_game(kHookB, 0u);
        } else {
            if (load<uint8_t>(kStatsFlag) == 0) call_game(kHookB, 1u);
            call_game(kHookB, 2u);
        }
        call_game(kClearSpriteFlags);
    }
    tail_call_game(kSetPhase, context, 0u);
}

// Jump stubs of the menu scene's sub-state table (0C1351C8, entries 8 and 10) into the screen handlers.
void jump_to_options_screen() {
    constexpr uint32_t kOptionsScreen = 0x0C11050E;       // options menu frame (menu_options_step, 5 rows)
    tail_call_game(kOptionsScreen);
}
void jump_to_sound_options_screen() {
    constexpr uint32_t kSoundOptionsScreen = 0x0C111A92;  // sound options frame (stereo/mono, volumes)
    tail_call_game(kSoundOptionsScreen);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C097A6E, mode_substate_dispatch, game::gfx::mode_substate_dispatch)
VS2_GAME_FUNCTION(0x0C097A84, mode_substate_announce, game::gfx::mode_substate_announce)
VS2_GAME_FUNCTION(0x0C097C9C, mode_substate_digit_row, game::gfx::mode_substate_digit_row)
VS2_GAME_FUNCTION(0x0C09787E, mode_substate_player_list, game::gfx::mode_substate_player_list)
VS2_GAME_FUNCTION(0x0C0A7F66, menu_jump_options_screen, game::gfx::jump_to_options_screen)
VS2_GAME_FUNCTION(0x0C0A7F72, menu_jump_sound_options_screen, game::gfx::jump_to_sound_options_screen)
VS2_GAME_FUNCTION(0x0C0E0508, mode_set_entry_state, game::gfx::mode_set_entry_state)
VS2_GAME_FUNCTION(0x0C0A4D46, mode_reset_to_phase_0, game::gfx::mode_reset_to_phase_0)
