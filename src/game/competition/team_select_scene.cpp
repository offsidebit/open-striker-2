// The team selection state of the match scene (state 4, scene_team_select_dispatch, handlers 0C1346A0 by the
// sub-state): 0 moves on, 1 sets the screen up (music, assets, the session record's selection bytes), 2 runs the
// team selection screen until it is done and then prepares the match entry (phase 10), 3 hands over to the
// competition of the match mode (group draw, bracket, a match start) and selects its slot.
//
// The session record (0C2DA628) is the team selection screen's: +0 its step (7 once the teams are chosen), +1 and
// +2 selection bytes set per match mode (+2 above 1: a second human side), +6064 the cells the group and bracket
// draws read.
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "competition/scene_steps.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "player/functions.h"
#include "save/functions.h"
#include "sound/functions.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kTeamSelectStep = 0x0C08099C;        // team_select_screen_step(record) -> 0 while it runs
constexpr uint32_t kDrawBracket = 0x0C0868B6;           // bracket_draw(record, cells, count)
constexpr uint32_t kPickRandomEntries = 0x0C085D6C;     // competition_pick_random_entries(out, source)

constexpr uint32_t kSessionStep = 0, kSessionByte1 = 1, kSessionSides = 2, kSessionCells = 6064;
constexpr int8_t kStepTeamsChosen = 7;
constexpr uint32_t kMatchRecordFlag10 = 10;              // u8 of the match record (context +12)
constexpr uint32_t kRandomPicksPointer = 0x0C2E48F4;     // where competition_pick_random_entries writes
constexpr uint32_t kSideFlagA = 0x0C1A08A8, kSideFlagB = 0x0C1A08A9;   // u8 each
constexpr uint32_t kPendingRequest = 0x0C345FA6;         // u8: a memory-card request is outstanding
// Cleared before the match entry phase.
constexpr uint32_t kFadeFrame = 0x0C29DD20;              // s32: frames of the fade drawn so far
constexpr uint32_t kMenuChoice = 0x0C29DD24;             // u8
constexpr uint32_t kMenuCursor = 0x0C2DB4A0;             // two s8
constexpr uint32_t kPaused = 0x0C2D82B0;                 // s16: non-zero while the game is paused

constexpr uint32_t kSpriteLayer = 3, kTitleX = 4, kSubtitleX = 10, kTitleY = 6;
constexpr uint32_t kSubtitleFrame = 21677;
constexpr uint32_t kMatchEntryPhase = 10;
constexpr uint32_t kChannelB = 11, kChannelC = 9, kChannelCount = 11;

void store_session_byte(uint32_t offset, uint8_t value) { store<uint8_t>(session_record() + offset, value); }

// The screen's title sprite (frame by match mode) and, in modes 5..8, a subtitle below it.
void place_title_sprites(int32_t mode) {
    uint32_t title;
    bool subtitle = false;
    switch (mode) {
        case 3: title = 21676; break;
        case 2: title = 21681; break;
        case 1: title = 21684; break;
        case 4: title = 21680; break;
        case 6: title = 21679, subtitle = true; break;
        case 5:
        case 8:
        case 7: title = 21682, subtitle = true; break;
        default: return;
    }
    call::sprite_layer_alloc(kSpriteLayer, kTitleX, kTitleY, title);
    if (subtitle) call::sprite_layer_alloc(kSpriteLayer, kSubtitleX, kTitleY, kSubtitleFrame);
}

}  // namespace

// Sub-state 0: moves on at once. Returns the new sub-state (what the original leaves in r0).
int32_t team_select_begin(ContextPointer context) { return advance_substate(context, 1); }

// Sub-state 1: clears the sprite layers, re-initialises the layer slots, loads the screen's music (sound 500 and
// track 43 for the group stage, 481 and 29 otherwise), updates the screen's assets and group 29, resets the
// session record and sets its step (3) and selection bytes by the match mode. Returns the new sub-state.
int32_t team_select_set_up(ContextPointer context) {
    const GuestFrame frame(8);   // r13 and the return address
    call_game(kClearLayerFlagsThunk);
    call::util_init_six_slots();
    if (match_mode(context) == 1) {
        call::snd_channel_load_sound(500u, kChannelB, 4u);
        call::snd_play_track(43);
    } else {
        call::snd_channel_load_sound(481u, kChannelB, 4u);
        call::snd_play_track(29);
    }
    call::asset_slot_update(team_select_asset_group(match_mode(context)));
    call::asset_slot_update(29u);
    call::ai_reset_group_record(session_record());
    switch (match_mode(context)) {
        case 2:
            store_session_byte(kSessionSides, 1);
            store_session_byte(kSessionByte1, 4);
            break;   // the step stays as the reset left it
        case 4:
            store_session_byte(kSessionSides, 1);
            store_session_byte(kSessionByte1, 5);
            store_session_byte(kSessionStep, 3);
            break;
        case 7:
        case 5:
        case 8:
            store_session_byte(kSessionSides, 2);
            store_session_byte(kSessionStep, 3);
            break;
        case 6:
            store_session_byte(kSessionSides, load<int8_t>(kSideFlagA) != 0 || load<int8_t>(kSideFlagB) != 0 ? 1 : 2);
            store_session_byte(kSessionByte1, 2);
            store_session_byte(kSessionStep, 3);
            break;
        default: break;
    }
    return advance_substate(context, 1);
}

// Sub-state 2: places the title sprites and runs the team selection screen. While it runs nothing else happens;
// when it is done but its step is not 7 the scene moves on. At step 7 (the teams chosen) it cues sound command 12,
// clears the layers, releases the screen's assets, turns modes 7 and 8 into mode 5 (re-initialising the state
// block), raises the memory-card request in modes 5 and 6 (updates asset group 25 otherwise), releases sound
// channels 11..1, enters the match entry phase, clears the fade and menu globals, loads two sounds and plays track
// 28 (a tail call).
void team_select_run_screen(ContextPointer context) {
    {
        const GuestFrame frame(12);   // r12, r13 and the return address
        call::sprite_layer_clear_flags_all();
        call::hud_place_panel_cells(4u);
        place_title_sprites(match_mode(context));
        if (call_game<int32_t>(kTeamSelectStep, session_record()) == 0) return;
        if (load<int8_t>(session_record() + kSessionStep) != kStepTeamsChosen) {
            advance_substate(context, 1);
            return;
        }
        call::snd_cue_cmd_12(127u);
        call::sprite_layer_clear_flags_all();
        call::asset_group_release_all(team_select_asset_group(match_mode(context)));
        call::asset_group_release_all(29u);
        const int32_t mode = match_mode(context);
        if (mode == 8 || mode == 7) {
            call::match_init_state_block();
            store<int16_t>(match_state(context) + kStateMode, 5);
        }
        const int32_t entryMode = match_mode(context);
        if (entryMode == 5 || entryMode == 6)
            store<uint8_t>(kPendingRequest, 1);
        else
            call::asset_slot_update(25u);
        for (int32_t channel = kChannelCount;;) {
            call::snd_channel_release(static_cast<uint32_t>(channel));
            if (--channel <= 0) break;
            loop_back_edge(0x0C099084);
        }
        call::match_set_phase(kMatchEntryPhase);
        store<int32_t>(kFadeFrame, 0);
        store<uint8_t>(kMenuChoice, 0);
        store<uint8_t>(kMenuCursor, 0);
        store<uint8_t>(kMenuCursor + 1, 0);
        store<int16_t>(kPaused, 0);
        call::snd_channel_load_sound(512u, kChannelC, 32u);
        call::snd_channel_load_sound(480u, kChannelB, 4u);
    }
    call::snd_play_track.tail(28);
}

// Sub-state 3: releases the screen's assets, updates both ports' save records, clears the match record's flag +10
// when a second human side plays a competition (modes 1..3), then starts what the match mode calls for and selects
// its slot (a tail call): 3 the session's box (slot 8), 2 the bracket (6), 1 the groups (5), 7 and 5 a match
// (9; mode 7 with two sides), 4 random picks (10), 8 a match slot (9); mode 6 starts a match with stadium board 4
// and ends the match setup as usual.
void team_select_start_match(ContextPointer context) {
    uint32_t slot;
    {
        const GuestFrame frame(12);   // r12, r13 and the return address
        call::sprite_layer_clear_flags_all();
        call::asset_group_release_all(team_select_asset_group(match_mode(context)));
        call::asset_group_release_all(29u);
        call::save_update_record(0u);
        call::save_update_record(1u);
        const int32_t mode = match_mode(context);
        if ((mode == 1 || mode == 2 || mode == 3) && load<int8_t>(session_record() + kSessionSides) > 1) {
            const auto matchRecord = [context] { return load<uint32_t>(context.address + fields::kMatchRecord); };
            if (load<int8_t>(matchRecord() + kMatchRecordFlag10) == 1)
                store<uint8_t>(matchRecord() + kMatchRecordFlag10, 0);
        }
        const uint32_t session = session_record();
        switch (match_mode(context)) {
            case 3:
                call::hud_draw_box_clamped(session);
                slot = 8;
                break;
            case 2:
                call_game(kDrawBracket, knockout_record(), session + kSessionCells,
                          static_cast<int32_t>(load<int8_t>(session + kSessionByte1)));
                slot = 6;
                break;
            case 1:
                call::group_draw(group_record(), session + kSessionCells);
                slot = 5;
                break;
            case 7:
                store<uint8_t>(session + kSessionSides, 1);
                call::competition_start_match_twin(session_record());
                slot = 9;
                break;
            case 5:
                call::competition_start_match(session);
                slot = 9;
                break;
            case 4:
                call_game(kPickRandomEntries, load<uint32_t>(kRandomPicksPointer), session);
                slot = 10;
                break;
            case 8:
                store<uint8_t>(session + kSessionSides, 1);
                call::match_init_slot_and_clear_flags(session_record());
                slot = 9;
                break;
            case 6:
                call::competition_start_match(session);
                show_stadium_board(context, 4, 0);
                finish_match_setup(context);
                return;
            default: return;
        }
    }
    call::match_select_slot.tail(slot);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C098E24, scene_team_select_counter_bump, game::competition::team_select_begin)
VS2_GAME_FUNCTION(0x0C098E4C, scene_team_select_reset_group, game::competition::team_select_set_up)
VS2_GAME_FUNCTION(0x0C098F5A, scene_team_select_run_screen, game::competition::team_select_run_screen)
VS2_GAME_FUNCTION(0x0C0990DA, scene_team_select_start_match, game::competition::team_select_start_match)
