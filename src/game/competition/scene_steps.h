// What the competition scene handlers share: the scene handlers of the match scene's competition states (team
// selection, group stage, knockout bracket) run on the match context (the game's current object, r14) and step
// through their sub-states by bumping the sub-state of the match state record. Every accessor re-reads the pointer
// it goes through, as the originals do between their calls.
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/controller_fields.h"

namespace vs2::game::competition::scene_steps {

namespace fields = match::controller_fields;

// The match state record (+52 of the context).
constexpr uint32_t kStateMode = 8;        // s16: the match mode (1 group stage, 2 and 12 knockout, 3 session...)
constexpr uint32_t kStateSubstate = 14;   // s16: the scene's sub-state (the dispatchers' table index)
constexpr uint32_t kStateTimer = 28;      // u32: frames until the match scene moves on

// The competition records, one per match mode, each reached through a global pointer (competition_steps.cpp).
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kGroupRecordPointer = 0x0C2DB3D8;
constexpr uint32_t kKnockoutRecordPointer = 0x0C2DB094;

inline uint32_t session_record() { return load<uint32_t>(kSessionRecordPointer); }
inline uint32_t group_record() { return load<uint32_t>(kGroupRecordPointer); }
inline uint32_t knockout_record() { return load<uint32_t>(kKnockoutRecordPointer); }

inline uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + fields::kMatchState); }
inline int32_t match_mode(ContextPointer context) { return load<int16_t>(match_state(context) + kStateMode); }

// Moves the scene `steps` sub-states on. Returns the new sub-state as the originals leave it in r0 (the
// sign-extended halfword plus `steps`, before the store cuts it to 16 bits).
inline int32_t advance_substate(ContextPointer context, int32_t steps) {
    const uint32_t state = match_state(context);
    const int32_t substate = load<int16_t>(state + kStateSubstate) + steps;
    store<int16_t>(state + kStateSubstate, static_cast<int16_t>(substate));
    return substate;
}

inline void set_state_timer(ContextPointer context, uint32_t frames) {
    store<uint32_t>(match_state(context) + kStateTimer, frames);
}

// The state record of the controller (+32), the target of the stadium board and of the player state bytes.
inline uint32_t state_record(ContextPointer context) { return load<uint32_t>(context.address + fields::kStateRecord); }

// The asset group of the team selection screens of match mode `mode`: 28 for the group stage, 60 for the session
// mode, 59 otherwise.
inline uint32_t team_select_asset_group(int32_t mode) { return mode == 1 ? 28u : mode == 3 ? 60u : 59u; }

// stadium_show_board(state record, board, choice): choice 0 picks one of the board's lines at random.
inline void show_stadium_board(ContextPointer context, int32_t board, int32_t choice) {
    constexpr uint32_t kShowBoard = 0x0C0FD0C8;
    call_game(kShowBoard, state_record(context), static_cast<uint32_t>(board), static_cast<uint32_t>(choice));
}

// rand_float_abs() scaled to 0..100, as the originals multiply it.
inline float random_percent() {
    constexpr uint32_t kRandomFloat = 0x0C10AA1C;
    return call_game<float>(kRandomFloat) * 100.0f;
}

// The callees the handlers share.
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;        // sprite_layer_clear_flags_all()
constexpr uint32_t kClearLayerFlagsThunk = 0x0C0E9070;   // the same through its jump stub
constexpr uint32_t kResetLayers = 0x0C0EC0FC;            // util_init_six_slots()
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;        // asset_slot_update(group)
constexpr uint32_t kReleaseGroup = 0x0C0EC45C;           // asset_group_release_all(group)
constexpr uint32_t kLoadSound = 0x0C1246BC;              // snd_channel_load_sound(sound, channel, flags)
constexpr uint32_t kReleaseChannel = 0x0C124834;         // snd_channel_release(channel)
constexpr uint32_t kPlayTrack = 0x0C115FE4;              // snd_play_track(track)
constexpr uint32_t kPlayEffect = 0x0C116052;             // snd_play_se_command_3(sound)
constexpr uint32_t kSelectSlot = 0x0C09A972;             // match_select_slot(slot)
constexpr uint32_t kReadStateBytes = 0x0C0F94FA;         // player_read_state_bytes(state record)
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;        // hud_place_panel_cells(layer)
constexpr uint32_t kRankStatColumns = 0x0C08B040;        // hud_rank_three_stat_columns(group record)

// Most match setups end the same way: the player state bytes, slot 2 and a 45-frame wait.
inline void finish_match_setup(ContextPointer context) {
    constexpr uint32_t kSetupSlot = 2, kSetupFrames = 45;
    call_game(kReadStateBytes, state_record(context));
    call_game(kSelectSlot, kSetupSlot);
    set_state_timer(context, kSetupFrames);
}

}  // namespace vs2::game::competition::scene_steps
