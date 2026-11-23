// Resets of the match-state globals at game start and between matches.
//
// Both functions only store constants into scattered globals; the globals'
// meanings are not established, so each reset is written as the ordered list
// of stores the original performs.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

struct GlobalStore {
    uint32_t address;
    uint8_t size;    // bytes: 1, 2 or 4
    uint32_t value;
};

template <size_t N>
void apply(const GlobalStore (&stores)[N]) {
    for (const GlobalStore& s : stores) {
        switch (s.size) {
            case 1: store<uint8_t>(s.address, static_cast<uint8_t>(s.value)); break;
            case 2: store<uint16_t>(s.address, static_cast<uint16_t>(s.value)); break;
            default: store<uint32_t>(s.address, s.value); break;
        }
    }
}

}  // namespace

// match_reset_game_state: clears the game-state block around 0C35DEC0 (and three words
// near 0C35D8A8) at game start; 0C35DEC0 is set to 1 and 0C35DEB6 to 0xFF.
void reset_game_state() {
    static constexpr GlobalStore kStores[] = {
        {0x0C35DEC3, 1, 0}, {0x0C35DEC2, 1, 0},    {0x0C35DEC1, 1, 0}, {0x0C35DEC4, 4, 0}, {0x0C35DEC8, 4, 0},
        {0x0C35DEC0, 1, 1}, {0x0C35DEBB, 1, 0},    {0x0C35DEBC, 1, 0}, {0x0C35DEBD, 1, 0}, {0x0C35D8A8, 4, 0},
        {0x0C35DEB5, 1, 0}, {0x0C35DEB6, 1, 0xFF}, {0x0C35DEB7, 1, 0}, {0x0C35DEB8, 1, 0}, {0x0C35D8AC, 4, 0},
        {0x0C35D8B0, 4, 0}, {0x0C35DEB9, 1, 0},    {0x0C35DEBA, 1, 0}, {0x0C35DEBE, 1, 0}, {0x0C35DEBF, 1, 0},
    };
    apply(kStores);
}

// match_reset_vars: clears the match variables around 0C349F00. A non-zero
// `full` (only its low byte counts) first also resets 0C349F16 to 0xFF and
// clears 0C349F2A and 0C345FA5. Ends with 0C349E34 = 1 and 0C349F44/45 = 0xFF.
void reset_match_vars(uint8_t full) {
    static constexpr GlobalStore kFullOnly[] = {
        {0x0C349F16, 1, 0xFF},
        {0x0C349F2A, 1, 0},
        {0x0C345FA5, 1, 0},
    };
    static constexpr GlobalStore kAlways[] = {
        {0x0C349E30, 1, 0}, {0x0C349E32, 1, 0}, {0x0C349E33, 1, 0},    {0x0C349F2E, 2, 0},    {0x0C349F30, 2, 0},
        {0x0C349F19, 1, 0}, {0x0C349F1A, 1, 0}, {0x0C349F17, 1, 0},    {0x0C349F18, 1, 0},    {0x0C349E35, 1, 0},
        {0x0C349F38, 4, 0}, {0x0C349F34, 4, 0}, {0x0C349F28, 1, 0},    {0x0C345FAC, 4, 0},    {0x0C345FA6, 1, 0},
        {0x0C345FA7, 1, 0}, {0x0C345FA8, 1, 0}, {0x0C349F1C, 1, 0},    {0x0C349F1B, 1, 0},    {0x0C349F1D, 1, 0},
        {0x0C349F20, 1, 0}, {0x0C349F21, 1, 0}, {0x0C349F22, 1, 0},    {0x0C349F23, 1, 0},    {0x0C349F24, 1, 0},
        {0x0C349F26, 1, 0}, {0x0C349F25, 1, 0}, {0x0C349F3C, 4, 0},    {0x0C349F40, 4, 0},    {0x0C349F29, 1, 0},
        {0x0C349F1E, 1, 0}, {0x0C349F27, 1, 0}, {0x0C349F32, 2, 0},    {0x0C349E31, 1, 0},    {0x0C349E34, 1, 1},
        {0x0C349F2B, 1, 0}, {0x0C349F2C, 1, 0}, {0x0C349F44, 1, 0xFF}, {0x0C349F45, 1, 0xFF},
    };
    if (full != 0) apply(kFullOnly);
    apply(kAlways);
}

// match_reset_kickoff_state: resets the kick-off state: clears the sprite layer flags and
// the gauge layers, clears the globals around 0C25B77C, copies the current
// slot byte to 0C25B785, and sets up three words of the match state - in
// state 6 all cleared; otherwise +56 from the 0C17B66C entry chosen by
// match_mode_setting_column2, and +48 and +52 either cleared (while 0C25B77C is
// set - it was cleared just before, but the original tests it) or taken from
// the 0C17B620 entry chosen by match_phase_stat_code and 300. Then clears the event
// globals around 0C2E4718, runs snd_queues_reset and clears 0C2C0244 and the
// match state's first two bytes.
void reset_kickoff_state(ContextPointer context) {
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;    // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kResetGauges = 0x0C0EC024;         // hud_reset_gauge_layers()
    constexpr uint32_t kModeSetting = 0x0C1131AE;         // match_mode_setting_column2() -> u8 index
    constexpr uint32_t kPickEntry = 0x0C113164;           // match_phase_stat_code() -> u8 index
    constexpr uint32_t kAfterReset = 0x0C0765CA;          // snd_queues_reset()
    constexpr uint32_t kSettingTable = 0x0C17B66C, kEntryTable = 0x0C17B620;    // s32 per index
    constexpr uint32_t kFlag25B77C = 0x0C25B77C;
    constexpr uint32_t kStateKind = 8;                    // s16 in the match state
    constexpr uint32_t kWord48 = 48, kWord52 = 52, kWord56 = 56;
    constexpr int16_t kKindCleared = 6;
    constexpr int32_t kWord52Default = 300;
    static constexpr GlobalStore kFirstStores[] = {
        {0x0C2E46BC, 2, 0},
        {kFlag25B77C, 4, 0},
        {0x0C25B780, 4, 0},
        {0x0C25B784, 1, 0},
    };
    static constexpr GlobalStore kEventStores[] = {
        {0x0C2E4720, 4, 0}, {0x0C2E4724, 4, 0}, {0x0C2E4728, 4, 0}, {0x0C2E471C, 1, 0}, {0x0C2E471B, 1, 0},
        {0x0C2E471A, 1, 0}, {0x0C2E4719, 1, 0}, {0x0C2E4718, 1, 0}, {0x0C2E471D, 1, 0},
    };
    GuestFrame frame(12);    // r13, r8 and pr
    const MatchContext match(context);
    call_game(kClearSpriteFlags);
    call_game(kResetGauges);
    apply(kFirstStores);
    store<int8_t>(0x0C25B785, MatchRecord(context).current_slot());
    const auto table_entry = [](uint32_t table, uint32_t index_function) {
        return load<int32_t>(table + 4 * (call_game<uint32_t>(index_function) & 0xFF));
    };
    if (load<int16_t>(match.match_state() + kStateKind) == kKindCleared) {
        store<int32_t>(match.match_state() + kWord48, 0);
        store<int32_t>(match.match_state() + kWord56, 0);
        store<int32_t>(match.match_state() + kWord52, 0);
    } else if (load<uint32_t>(kFlag25B77C) != 0) {
        store<int32_t>(match.match_state() + kWord48, 0);
        const uint32_t word56 = match.match_state() + kWord56;
        store<int32_t>(word56, table_entry(kSettingTable, kModeSetting));
        store<int32_t>(match.match_state() + kWord52, 0);
    } else {
        const uint32_t word48 = match.match_state() + kWord48;
        store<int32_t>(word48, table_entry(kEntryTable, kPickEntry));
        const uint32_t word56 = match.match_state() + kWord56;
        store<int32_t>(word56, table_entry(kSettingTable, kModeSetting));
        store<int32_t>(match.match_state() + kWord52, kWord52Default);
    }
    apply(kEventStores);
    call_game(kAfterReset);
    store<uint32_t>(0x0C2C0244, 0);
    const uint32_t state = match.match_state();
    store<uint8_t>(state + 1, 0);
    store<uint8_t>(state, 0);
}

// match_reset_state (0C115660): the full reset back to the start of the game, on the match controller:
// clears the reset request byte 0C1A0914, runs match_undo_setup when the match state's word +0x4C is set, stops
// the sound (cue commands 8 and 12 with 127 around the stop-all), re-initialises the match state block,
// clears the pause flag and sets phase 1, then sub-state 6 (also saved to 0C25B764) with a 1800-frame timer
// and five halfwords of the state cleared; releases sound channels 11..1, loads sound 507 on channel 10,
// releases the slot tables, the HUD banners, asset slots 0..22 and asset groups 0..62, draws and flushes a
// frame, reloads the language pack and asset group 13 and resets the match variables. Finally it re-links
// the controller's embedded records (+0x5C -> +0x51E4 cleared, +0x60 -> +0x51E8 set to 1, the match record
// +0x0C -> +0x47C8), initialises the state block again and clears the state's word +0x54.
// The original leaves 84 in the result register (the last offset it used); it is returned so.
int32_t reset_state(ContextPointer context) {
    constexpr uint32_t kResetRequest = 0x0C1A0914;    // u8
    constexpr uint32_t kPaused = 0x0C2D82B0;          // s16
    constexpr uint32_t kSavedSubstate = 0x0C25B764;   // u8
    constexpr uint32_t kSideMarks = 0x0C2C0248;       // two s32 words
    constexpr uint32_t kModeSetup = 0x0C097610;       // match_undo_setup()
    constexpr uint32_t kCueCommand8 = 0x0C115F4A;     // snd_cue_cmd_8()
    constexpr uint32_t kStopAllSounds = 0x0C115F5A;   // snd_send_stop_all()
    constexpr uint32_t kCueCommand12 = 0x0C115F88;    // snd_cue_cmd_12(value)
    constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;  // match_init_state_block()
    constexpr uint32_t kSetPhase = 0x0C0A4A48;        // match_set_phase(phase)
    constexpr uint32_t kReleaseChannel = 0x0C124834;  // snd_channel_release(channel)
    constexpr uint32_t kLoadSound = 0x0C1246BC;       // snd_channel_load_sound(sound, channel, bank)
    constexpr uint32_t kReleaseSlotTable = 0x0C116AA2;   // slot_table_release(): ignores the two arguments
    constexpr uint32_t kResetBanners = 0x0C09A9AA;    // hud_reset_banners()
    constexpr uint32_t kReleaseAssetSlot = 0x0C0EC2D2;   // asset_release_slot(slot)
    constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;  // asset_group_release_all(group)
    constexpr uint32_t kDrawAllLayers = 0x0C122C7E;   // sprite_layer_draw_all()
    constexpr uint32_t kFlushFrame = 0x0C025980;      // gfx_flush_frame()
    constexpr uint32_t kLoadLanguagePack = 0x0C0ED594;   // asset_load_lang_pack()
    constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C; // asset_slot_update(group)
    constexpr uint32_t kResetVars = 0x0C11904C;       // match_reset_vars(mode)
    constexpr uint32_t kWord4C = 0x4C, kTimer = 0x18, kSubstate = 0x06, kWord54 = 0x54;
    constexpr uint32_t kClearedHalfwords[] = {0x10, 0x14, 0x0A, 0x0E, 0x08};   // in the original's order
    constexpr uint32_t kLinkA = 0x5C, kLinkB = 0x60, kRecordA = 0x51E4, kRecordB = 0x51E8, kMatchRecord = 0x47C8;
    constexpr uint32_t kCueVolume = 127;
    constexpr int32_t kStartTimer = 1800;
    constexpr int16_t kStartSubstate = 6;
    constexpr uint32_t kLastChannel = 11, kStartSound = 507, kStartSoundChannel = 10, kStartSoundBank = 32;
    constexpr uint32_t kSlotTableKindA = 0x7013, kSlotTableKindB = 0x7017;
    constexpr uint32_t kAssetSlots = 23, kAssetGroups = 63, kMenuAssetGroup = 13;
    const MatchContext match(context);
    const uint32_t controller = context.address;
    {
        // Saved r10..r13 and pr.
        GuestFrame frame(20);
        store<uint8_t>(kResetRequest, 0);
        if (load<uint32_t>(match.match_state() + kWord4C) != 0) call_game(kModeSetup);
        call_game(kCueCommand8);
        call_game(kStopAllSounds);
        call_game(kCueCommand12, kCueVolume);
        call_game(kInitStateBlock);
        store<int16_t>(kPaused, 0);
        call_game(kSetPhase, 1);
        store<int32_t>(match.match_state() + kTimer, kStartTimer);
        store<int16_t>(match.match_state() + kSubstate, kStartSubstate);
        store<uint8_t>(kSavedSubstate, static_cast<uint8_t>(kStartSubstate));
        for (const uint32_t offset : kClearedHalfwords) store<int16_t>(match.match_state() + offset, 0);
        store<uint32_t>(kSideMarks, 0);
        store<uint32_t>(kSideMarks + 4, 0);
        for (uint32_t channel = kLastChannel; channel > 0; --channel) call_game(kReleaseChannel, channel);
        call_game(kLoadSound, kStartSound, kStartSoundChannel, kStartSoundBank);
        call_game(kReleaseSlotTable, 0, kSlotTableKindA);
        call_game(kReleaseSlotTable, 1, kSlotTableKindA);
        call_game(kReleaseSlotTable, 0, kSlotTableKindB);
        call_game(kResetBanners);
        for (uint32_t slot = 0; slot < kAssetSlots; ++slot) call_game(kReleaseAssetSlot, slot);
        for (uint32_t group = 0; group < kAssetGroups; ++group) call_game(kReleaseAssetGroup, group);
        call_game(kDrawAllLayers);
        call_game(kFlushFrame);
        call_game(kLoadLanguagePack);
        call_game(kAssetSlotUpdate, kMenuAssetGroup);
        call_game(kResetVars, 0);
        store<uint32_t>(controller + kLinkA, controller + kRecordA);
        store<uint32_t>(load<uint32_t>(controller + kLinkA), 0);
        store<uint32_t>(controller + kLinkB, controller + kRecordB);
        store<uint32_t>(controller + kRecordB, 1);
        store<uint32_t>(controller + 0x0C, controller + kMatchRecord);
        call_game(kInitStateBlock);
    }
    store<uint32_t>(match.match_state() + kWord54, 0);
    return static_cast<int32_t>(kWord54);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10AA64, match_reset_game_state, game::match::reset_game_state)
VS2_GAME_FUNCTION(0x0C11904C, match_reset_vars, game::match::reset_match_vars)
VS2_GAME_FUNCTION(0x0C0BD924, match_reset_kickoff_state, game::match::reset_kickoff_state)
VS2_GAME_FUNCTION(0x0C115660, match_reset_state, game::match::reset_state)
