// The match scene's states after a competition is decided, and the group stage's end:
//   * state 8 (session round, handlers 0C1346CC), sub-state 4: back to the title (phase 7).
//   * state 13 (scene_match_intro_table_jump, handlers 0C1346E0), entered once the knockout of match mode 12 (the
//     knockout that follows the group stage) is won: the end screen with the winner's music and the bracket's marker
//     panel, a memory-card save, then either a bonus match of the winner (match mode 14) or the title.
//   * state 14 (scene_match_result_table_jump, handlers 0C1346F0), entered once every pairing of a session (league)
//     is played: the final table, the end screen with the top three teams written into the knockout record, a
//     memory-card save, then a bonus match of the session's winner (match mode 13, sessions of 8 teams or more) or
//     the title.
//   * state 5 (group stage, handlers 0C1346B0), sub-states 4 and 5: the group table once the three rounds are played,
//     then either the knockout (match mode 12, slot 6) or the end of the competition (slot 12).
// The dispatchers ignore what the handlers leave in r0, so the handlers return nothing.
//
// The knockout record (*0C2DB094) holds, for these screens: +7 1 when the Christmas asset group is loaded, s16 +8
// cleared, and from +68 {mark, team code} byte pairs: +72/+73 the winner (mark 'p': nobody plays it), +68/+69 the
// first, +70/+71 the second and +78/+79 the third of a session.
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
#include "player/team/functions.h"
#include "save/functions.h"
#include "sound/functions.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kIntroHandlers = 0x0C1346E0;          // state 13's handler table, by the sub-state
constexpr uint32_t kResultHandlers = 0x0C1346F0;         // state 14's handler table, by the sub-state

constexpr uint32_t kSlotTableRelease = 0x0C116AA2;       // slot_table_release(0, block)
constexpr uint32_t kSetUpSides = 0x0C0855FA;             // match_set_up_sides(first cell, second cell, swap, mode)
constexpr uint32_t kDecodeBitfieldRow = 0x0C08BE68;      // hud_decode_signed_bitfield_row(group record, knockout)

constexpr uint32_t kSettingsFlags = 0x0C2DB4E4;          // u32: the merged settings field
constexpr uint32_t kPendingRequest = 0x0C345FA6;         // u8: a memory-card request is outstanding
constexpr uint32_t kSceneSwitch = 0x0C2DCEBC;            // u32: 1 ends the match scene
constexpr uint32_t kStage = 0x0C349F2A;                  // u8: the current stage
constexpr uint32_t kStageGroups = 0x0C1A191C;            // u8 per stage: its asset group

constexpr uint32_t kChristmasGroup = 62, kPlainGroup = 55;   // the end screen's asset groups
constexpr uint32_t kSessionAssets = 44, kGroupTableAssets = 43;
constexpr uint32_t kAssetBlock = 28695;
constexpr uint32_t kChannelA = 10, kChannelB = 11;
constexpr uint32_t kTitleSlot = 25, kTitlePhase = 7, kCompetitionOverSlot = 12, kKnockoutSlot = 6;
constexpr int32_t kUnattended = 'p';
constexpr int16_t kModeKnockout = 12, kModeSessionBonus = 13, kModeCupBonus = 14;
constexpr uint32_t kBonusBoardLine = 2, kSessionBonusBoardLine = 10;
constexpr float kFirstDepth = 0x1.0385c4p-9f;    // 0x3B01C2E2
constexpr float kSecondDepth = 0x1.04d55p-9f;    // 0x3B026AA8

// The knockout record's fields used here.
constexpr uint32_t kKnockoutChristmas = 7;    // u8: 1 when the Christmas group is loaded
constexpr uint32_t kKnockoutWord8 = 8;        // u16, cleared
constexpr uint32_t kWinnerMark = 72, kWinnerTeam = 73;
constexpr uint32_t kFirstMark = 68, kFirstTeam = 69, kSecondMark = 70, kSecondTeam = 71;
constexpr uint32_t kThirdMark = 78, kThirdTeam = 79;

// The session record's fields used here (session_scene.cpp).
constexpr uint32_t kSessionStep = 0, kSessionTeams = 1, kSessionFrames = 13;
constexpr uint32_t kSessionMarks = 6064, kSessionRanking = 6182;

// The group record's resume flag (group_stage_scene.cpp).
constexpr uint32_t kGroupResume = 14;

constexpr uint32_t kContextMatchRecord = 12;   // context: the match record
constexpr uint32_t kMatchRecordByte10 = 10;    // u8 of the match record, cleared before a bonus match

// The {mark, team code} pair of the session team at place `place` of the ranking (the ranking's byte, an s8, picks
// the pair).
uint32_t ranked_team_pair(uint32_t place) {
    const uint32_t session = session_record();
    const int32_t team = load<int8_t>(session + kSessionRanking + place);
    return session + kSessionMarks + static_cast<uint32_t>(2 * team);
}

bool is_unattended(uint32_t pair) { return load<int8_t>(pair) == kUnattended; }

// The end screen's assets by the date: the Christmas group 62 (knockout record +7 set) from 24 December, else 55.
void load_end_screen_group(uint32_t frame) {
    call::engine_get_clock_year_month_day(frame + 8, frame, frame + 4);
    if (load<int32_t>(frame) == 12 && load<int32_t>(frame + 4) >= 24) {
        call::asset_slot_update(kChristmasGroup);
        store<uint8_t>(knockout_record() + kKnockoutChristmas, 1);
    } else {
        call::asset_slot_update(kPlainGroup);
        store<uint8_t>(knockout_record() + kKnockoutChristmas, 0);
    }
}

void raise_settings_flags(uint32_t bits) { store<uint32_t>(kSettingsFlags, load<uint32_t>(kSettingsFlags) | bits); }

// The two marker sprites (the first one's asset by the screen), the bracket's marker panel; once the panel is done,
// releases the end screen's asset group, moves the sub-state on and raises the memory-card request.
void end_marker_panel(ContextPointer context, uint32_t firstSprite) {
    const GuestFrame frame(4);   // pr
    call::sprite_layer_clear_flags_all();
    call::hud_place_panel_cells(4u);
    call::hud_draw_unit_sprite(firstSprite, 32.0f, 48.0f, kFirstDepth);
    call::hud_draw_unit_sprite(19591u, 0.0f, 56.0f, kSecondDepth);
    if (static_cast<uint32_t>(call::bracket_draw_marker_panel(knockout_record())) == 0) return;
    call::sprite_layer_clear_flags_all();
    call::asset_group_release_all(load<int8_t>(knockout_record() + kKnockoutChristmas) == 1 ? kChristmasGroup : kPlainGroup);
    advance_substate(context, 1);
    store<uint8_t>(kPendingRequest, 1);
}

// The bonus match's setup, from the knockout record's winner pair: the opponent is team 1 when the winner is team 0,
// else team 0 (the second cell's mark byte is whatever the stack held). Clears the match record's +10 and the
// winner's mark, sets the sides up, clears the scene switch, stores the board line, reads the player state bytes,
// selects slot 2, sets the match mode and a 45-frame wait.
void set_up_bonus_match(ContextPointer context, uint32_t frame, uint32_t boardLine, int16_t mode) {
    store<uint8_t>(frame + 5, load<int8_t>(knockout_record() + kWinnerTeam) == 0 ? 1 : 0);
    store<uint8_t>(load<uint32_t>(context.address + kContextMatchRecord) + kMatchRecordByte10, 0);
    store<uint8_t>(knockout_record() + kWinnerMark, 0);
    call_game(kSetUpSides, knockout_record() + kWinnerMark, frame + 4, frame, 0u);
    store<uint32_t>(kSceneSwitch, 0);
    call::util_store_byte_if_changed(state_record(context), boardLine);
    call::player_read_state_bytes(state_record(context));
    call::match_select_slot(2u);
    store<int16_t>(match_state(context) + kStateMode, mode);
    set_state_timer(context, 45);
}

// Back to the title: releases the scene's asset handles, updates asset group 25, raises the scene switch and enters
// phase 7.
void leave_to_title() {
    call::asset_release_scene_handles();
    call::asset_slot_update(kTitleSlot);
    store<uint32_t>(kSceneSwitch, 1);
    call::match_set_phase(kTitlePhase);
}

}  // namespace

// State 8, sub-state 4 (scene_match_intro_phase_7 @0C099868): releases the scene's asset handles, updates asset group
// 25 and enters phase 7 (match_set_phase, a tail call).
void session_round_leave(ContextPointer) {
    {
        const GuestFrame frame(4);   // pr
        call::asset_release_scene_handles();
        call::asset_slot_update(kTitleSlot);
    }
    call::match_set_phase.tail(kTitlePhase);
}

// State 13's dispatcher (scene_match_intro_table_jump @0C09987E): continues, as a tail call, into the handler its
// table lists for the sub-state.
void cup_end_dispatch(ContextPointer context) {
    const int32_t substate = load<int16_t>(match_state(context) + kStateSubstate);
    tail_call_game(load<uint32_t>(kIntroHandlers + 4 * static_cast<uint32_t>(substate)));
}

// State 13, sub-state 0 (scene_match_setup_counter_bump @0C09988C), and state 14, sub-state 0
// (scene_match_result_counter_bump @0C099B24): moves the sub-state on.
void end_counter_bump(ContextPointer context) { advance_substate(context, 1); }

// State 13, sub-state 1 (scene_match_clock_play @0C099896): resets the fade, loads the winner's music (sounds 486
// and 510, track 34, and bit 8 of the settings field; sounds 496 and 510 and track 45 when nobody plays the winner),
// the end screen's assets by the date, binds asset block 28695, clears the knockout record's +8, sets bit 8 again
// unless the winner is unattended and moves on.
void cup_end_clock_play(ContextPointer context) {
    const GuestFrame frame(24);   // r13, r12, pr and three words for the date
    call::screen_fade_reset();
    if (load<int8_t>(knockout_record() + kWinnerMark) == kUnattended) {
        call::snd_channel_load_sound(496u, kChannelB, 4u);
        call::snd_channel_load_sound(510u, kChannelA, 32u);
        call::snd_play_track(45u);
    } else {
        call::snd_channel_load_sound(486u, kChannelB, 4u);
        call::snd_channel_load_sound(510u, kChannelA, 32u);
        call::snd_play_track(34u);
        raise_settings_flags(256);
    }
    load_end_screen_group(frame[0]);
    call::hud_bind_asset_block_28695(0u, kAssetBlock);
    store<uint16_t>(knockout_record() + kKnockoutWord8, 0);
    if (load<int8_t>(knockout_record() + kWinnerMark) != kUnattended) raise_settings_flags(256);
    advance_substate(context, 1);
}

// State 13, sub-state 2 (scene_match_marker_panel @0C099998): the end screen's marker panel (first sprite 19594).
void cup_end_marker_panel(ContextPointer context) { end_marker_panel(context, 19594u); }

// State 13, sub-state 3 (scene_match_sides_release @0C099A08): while the memory-card request is pending, steps its
// flow (mode 4) and clears the request once it is done. Then releases sound channel 10 and asset block 28695 and
// either goes back to the title (the winner is unattended) or sets up the winner's bonus match (board line 2, match
// mode 14); both end with crowd cue 127.
void cup_end_next(ContextPointer context) {
    const GuestFrame frame(20);   // r13, r12, pr and 8 bytes: the second cell and the swap flag
    if (load<int8_t>(kPendingRequest) != 0) {
        if (static_cast<uint32_t>(call::vmu_card_sync_step(4u)) != 0) store<uint8_t>(kPendingRequest, 0);
        return;
    }
    call::snd_channel_release(kChannelA);
    call_game(kSlotTableRelease, 0u, kAssetBlock);
    if (load<int8_t>(knockout_record() + kWinnerMark) == kUnattended)
        leave_to_title();
    else
        set_up_bonus_match(context, frame[0], kBonusBoardLine, kModeCupBonus);
    call::snd_cue_cmd_12(127u);
}

// State 14's dispatcher (scene_match_result_table_jump @0C099B16).
void session_end_dispatch(ContextPointer context) {
    const int32_t substate = load<int16_t>(match_state(context) + kStateSubstate);
    tail_call_game(load<uint32_t>(kResultHandlers + 4 * static_cast<uint32_t>(substate)));
}

// State 14, sub-state 1 (scene_match_result_fade_clear @0C099B2E): resets the fade, clears the session record's
// bytes +4, +13 and +0 (its screen state), sets bit 10 of the settings field unless nobody plays the session's
// winner and moves on.
void session_end_fade(ContextPointer context) {
    const GuestFrame frame(8);   // r13 and pr
    call::screen_fade_reset();
    call::team_select_clear_flag_4(session_record());
    store<uint8_t>(session_record() + kSessionFrames, 0);
    store<uint8_t>(session_record() + kSessionStep, 0);
    if (!is_unattended(ranked_team_pair(0))) raise_settings_flags(1024);
    advance_substate(context, 1);
}

// State 14, sub-state 2 (scene_match_result_release_clock @0C099BC4): runs the session's table screen until it is
// done. When nobody plays any of the top three teams, releases asset group 44 and selects slot 12. Otherwise loads
// the end music (sounds 498 and 510, track 47), releases group 44, clears the sprite layers, loads the end screen's
// assets by the date, binds asset block 28695, clears the knockout record's +8, copies the {mark, team} pairs of the
// top three teams into it (the winner twice) and moves on.
void session_end_table(ContextPointer context) {
    const GuestFrame frame(24);   // r13, r12, pr and three words for the date
    if (call::hud_match_setup_screen(session_record()) == 0) return;
    if (is_unattended(ranked_team_pair(0)) && is_unattended(ranked_team_pair(1)) &&
        is_unattended(ranked_team_pair(2))) {
        call::asset_group_release_all(kSessionAssets);
        call::match_select_slot(kCompetitionOverSlot);
        return;
    }
    call::snd_channel_load_sound(498u, kChannelB, 4u);
    call::snd_channel_load_sound(510u, kChannelA, 32u);
    call::snd_play_track(47u);
    call::asset_group_release_all(kSessionAssets);
    call::sprite_layer_clear_flags_all();
    load_end_screen_group(frame[0]);
    call::hud_bind_asset_block_28695(0u, kAssetBlock);
    store<uint16_t>(knockout_record() + kKnockoutWord8, 0);
    const auto copy = [](uint32_t place, uint32_t mark, uint32_t team) {
        store<uint8_t>(knockout_record() + team, load<uint8_t>(ranked_team_pair(place) + 1));
        store<uint8_t>(knockout_record() + mark, load<uint8_t>(ranked_team_pair(place)));
    };
    copy(0, kWinnerMark, kWinnerTeam);
    copy(0, kFirstMark, kFirstTeam);
    copy(1, kSecondMark, kSecondTeam);
    copy(2, kThirdMark, kThirdTeam);
    advance_substate(context, 1);
}

// State 14, sub-state 3 (scene_match_result_marker_panel @0C099D82): the end screen's marker panel (first sprite
// 19592).
void session_end_marker_panel(ContextPointer context) { end_marker_panel(context, 19592u); }

// State 14, sub-state 4 (scene_match_sides_setup @0C099E36): while the memory-card request is pending, steps its flow
// (mode 5) and clears the request once it is done. Then crowd cue 127, releases asset block 28695 and sound channel
// 10, clears the sprite layers and either sets up the winner's bonus match (board line 10, match mode 13: a session
// of 8 teams or more whose winner somebody plays) or goes back to the title.
void session_end_next(ContextPointer context) {
    const GuestFrame frame(20);   // r13, r12, pr and 8 bytes: the second cell and the swap flag
    if (load<int8_t>(kPendingRequest) != 0) {
        if (static_cast<uint32_t>(call::vmu_card_sync_step(5u)) != 0) store<uint8_t>(kPendingRequest, 0);
        return;
    }
    call::snd_cue_cmd_12(127u);
    call_game(kSlotTableRelease, 0u, kAssetBlock);
    call::snd_channel_release(kChannelA);
    call_game(kClearLayerFlagsThunk);
    if (load<int8_t>(knockout_record() + kWinnerMark) != kUnattended &&
        load<int8_t>(session_record() + kSessionTeams) >= 8)
        set_up_bonus_match(context, frame[0], kSessionBonusBoardLine, kModeSessionBonus);
    else
        leave_to_title();
}

// Group stage, sub-state 4 (scene_group_stage_release_panels @0C09953A): draws the group table panel until it is
// done, then clears the sprite layers, releases asset group 43 and sound channel 10; when the player's team goes
// through (hud_stat_panel_offset_check) moves on and resets the match variables, else selects slot 12 (both tail
// calls).
void group_stage_table_end(ContextPointer context) {
    bool through;
    {
        const GuestFrame frame(4);   // pr
        if (call::hud_draw_bordered_stat_panel(group_record()) == 0) return;
        call::sprite_layer_clear_flags_all();
        call::asset_group_release_all(kGroupTableAssets);
        call::snd_channel_release(kChannelA);
        through = call::hud_stat_panel_offset_check(group_record()) != 0;
        if (through) advance_substate(context, 1);
    }
    if (through)
        call::match_reset_vars.tail(0u);
    else
        call::match_select_slot.tail(kCompetitionOverSlot);
}

// Group stage, sub-state 5 (scene_group_stage_vmu_frame @0C099584): hands the group results to the knockout record
// (hud_decode_signed_bitfield_row), sets match mode 12 and selects the knockout's slot 6 (a tail call). When the
// group record's resume flag is 1 the VMU screen (mode 0) runs first, and only once it answers 3 or 4: then slot 6
// is selected, the sprite layers cleared, the stage's asset group released and the match variables reset (a tail
// call).
void group_stage_to_knockout(ContextPointer context) {
    bool resumed;
    {
        const GuestFrame frame(4);   // pr
        resumed = load<uint8_t>(group_record() + kGroupResume) == 1;
        if (resumed) {
            const uint32_t result = call::vmu_screen_frame(0u);
            if (result != 4 && result != 3) return;
        }
        const uint32_t knockout = knockout_record();
        call_game(kDecodeBitfieldRow, group_record(), knockout);
        store<int16_t>(match_state(context) + kStateMode, kModeKnockout);
        if (resumed) {
            call::match_select_slot(kKnockoutSlot);
            call::sprite_layer_clear_flags_all();
            call::asset_group_release_all(static_cast<uint32_t>(load<uint8_t>(kStageGroups + load<uint8_t>(kStage))));
        }
    }
    if (resumed)
        call::match_reset_vars.tail(0u);
    else
        call::match_select_slot.tail(kKnockoutSlot);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C099868, scene_match_intro_phase_7, game::competition::session_round_leave)
VS2_GAME_FUNCTION(0x0C09987E, scene_match_intro_table_jump, game::competition::cup_end_dispatch)
VS2_GAME_FUNCTION(0x0C09988C, scene_match_setup_counter_bump, game::competition::end_counter_bump)
VS2_GAME_FUNCTION(0x0C099896, scene_match_clock_play, game::competition::cup_end_clock_play)
VS2_GAME_FUNCTION(0x0C099998, scene_match_marker_panel, game::competition::cup_end_marker_panel)
VS2_GAME_FUNCTION(0x0C099A08, scene_match_sides_release, game::competition::cup_end_next)
VS2_GAME_FUNCTION(0x0C099B16, scene_match_result_table_jump, game::competition::session_end_dispatch)
VS2_GAME_FUNCTION(0x0C099B24, scene_match_result_counter_bump, game::competition::end_counter_bump)
VS2_GAME_FUNCTION(0x0C099B2E, scene_match_result_fade_clear, game::competition::session_end_fade)
VS2_GAME_FUNCTION(0x0C099BC4, scene_match_result_release_clock, game::competition::session_end_table)
VS2_GAME_FUNCTION(0x0C099D82, scene_match_result_marker_panel, game::competition::session_end_marker_panel)
VS2_GAME_FUNCTION(0x0C099E36, scene_match_sides_setup, game::competition::session_end_next)
VS2_GAME_FUNCTION(0x0C09953A, scene_group_stage_release_panels, game::competition::group_stage_table_end)
VS2_GAME_FUNCTION(0x0C099584, scene_group_stage_vmu_frame, game::competition::group_stage_to_knockout)
