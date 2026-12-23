// The match scene's end-of-match state (handlers 0C134704 by the sub-state): the dispatcher, the step that starts
// the end clock (the season's assets and music: the Christmas set from 24 December), the step that draws the
// knockout bracket's marker panel until it is done, and the plain sub-state bump. Also the kickoff step that
// begins a side's turn.
#include <cstdint>

#include "abi.h"
#include "competition/scene_steps.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kEndHandlers = 0x0C134704;           // the state's handler table, by the sub-state
constexpr uint32_t kFadeReset = 0x0C08F618;             // screen_fade_reset()
constexpr uint32_t kClockDate = 0x0C10A13A;             // engine_get_clock_year_month_day(&year, &month, &day)
constexpr uint32_t kBindAssetBlock = 0x0C116A08;        // hud_bind_asset_block_28695(0, block)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;        // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawMarkerPanel = 0x0C08818C;       // bracket_draw_marker_panel(knockout record) -> done
constexpr uint32_t kSettingsFlags = 0x0C2DB4E4;         // u32: the merged settings field
constexpr uint32_t kPendingRequest = 0x0C345FA6;        // u8: a memory-card request is outstanding

constexpr uint32_t kChristmasGroup = 62, kPlainGroup = 55;   // the end screen's asset groups
constexpr uint32_t kKnockoutChristmas = 7;   // u8 of the knockout record: 1 when the Christmas group is loaded
constexpr uint32_t kKnockoutWord8 = 8;       // u16 of the knockout record, cleared here
constexpr uint32_t kKnockoutByte72 = 72;     // s8 of the knockout record

}  // namespace

// Continues, as a tail call, into the handler the end state's table lists for the sub-state.
void match_end_dispatch(ContextPointer context) {
    const int32_t substate = load<int16_t>(match_state(context) + kStateSubstate);
    tail_call_game(load<uint32_t>(kEndHandlers + 4 * static_cast<uint32_t>(substate)));
}

// Moves the end state one sub-state on. Returns the new sub-state (r0).
int32_t match_end_counter_bump(ContextPointer context) { return advance_substate(context, 1); }

// Resets the fade, loads the end screen's assets (group 62 and the knockout record's +7 set from 24 December on,
// group 55 otherwise), its two sounds and track 47, binds asset block 28695, clears the knockout record's +8 and
// sets bit 9 of the settings field unless the record's +72 is 112. Returns the new sub-state.
int32_t match_end_clock_play(ContextPointer context) {
    GuestFrame frame(20);   // r13, pr and three words for the date
    call_game(kFadeReset);
    call_game(kClockDate, frame[8], frame[0], frame[4]);
    const bool christmas = load<int32_t>(frame[0]) == 12 && load<int32_t>(frame[4]) >= 24;
    if (christmas) {
        call_game(kAssetSlotUpdate, kChristmasGroup);
        store<uint8_t>(knockout_record() + kKnockoutChristmas, 1);
    } else {
        call_game(kAssetSlotUpdate, kPlainGroup);
        store<uint8_t>(knockout_record() + kKnockoutChristmas, 0);
    }
    call_game(kLoadSound, 498u, 11u, 4u);
    call_game(kLoadSound, 510u, 10u, 32u);
    call_game(kPlayTrack, 47u);
    call_game(kBindAssetBlock, 0u, 28695u);
    store<uint16_t>(knockout_record() + kKnockoutWord8, 0);
    if (load<int8_t>(knockout_record() + kKnockoutByte72) != 112)
        store<uint32_t>(kSettingsFlags, load<uint32_t>(kSettingsFlags) | 512u);
    return advance_substate(context, 1);
}

// Draws the two marker sprites and the bracket's marker panel; once the panel is done, releases the end screen's
// asset group, moves the sub-state on and raises the pending memory-card request. Returns 0 while the panel runs,
// the new sub-state after.
int32_t match_end_marker_panel(ContextPointer context) {
    GuestFrame frame(4);   // pr
    constexpr float kFirstDepth = 0x1.0385c4p-9f;    // 0x3B01C2E2
    constexpr float kSecondDepth = 0x1.04d55p-9f;    // 0x3B026AA8
    call_game(kClearLayerFlags);
    call_game(kPlacePanelCells, 4u);
    call_game(kDrawUnitSprite, 19593u, 32.0f, 48.0f, kFirstDepth);
    call_game(kDrawUnitSprite, 19591u, 0.0f, 56.0f, kSecondDepth);
    if (call_game<uint32_t>(kDrawMarkerPanel, knockout_record()) == 0) return 0;
    call_game(kClearLayerFlags);
    call_game(kReleaseGroup, load<int8_t>(knockout_record() + kKnockoutChristmas) == 1 ? kChristmasGroup : kPlainGroup);
    const int32_t substate = advance_substate(context, 1);
    store<uint8_t>(kPendingRequest, 1);
    return substate;
}

// scene_match_end_sides_release @0C09A0B8: waits for the memory card while its request is outstanding. Then fades the
// sound, releases channel 10 and asset block 28695 and either sets up the final that follows the bracket's last round
// (the bracket's open cell against the cell of the session's round 16), as match mode 15, or releases the scene and
// goes on to phase 7.
void match_end_release_sides(ContextPointer context) {
    constexpr uint32_t kCardSyncStep = 0x0C11E920;    // vmu_card_sync_step(6) -> done
    constexpr uint32_t kSoundFade = 0x0C115F88;       // snd_cue_cmd_12(frames)
    constexpr uint32_t kReleaseTable = 0x0C116AA2;    // slot_table_release(0, block)
    constexpr uint32_t kSetUpSides = 0x0C0855FA;      // match_set_up_sides(first cell, second cell, swap flag, mode)
    constexpr uint32_t kStoreByteIfChanged = 0x0C0F9532;    // util_store_byte_if_changed(state record, value)
    constexpr uint32_t kReleaseSceneHandles = 0x0C0A85F0;   // asset_release_scene_handles()
    constexpr uint32_t kSetPhase = 0x0C0A4A48;        // match_set_phase(phase)
    constexpr uint32_t kUndoRequest = 0x0C2DCEBC;     // word
    constexpr uint32_t kSessionRound = 1;             // s8 of the session record
    constexpr uint32_t kKnockoutByte73 = 73;          // s8 of the knockout record: the open cell's team
    constexpr int8_t kOpenCell = 112, kFinalRound = 16;
    constexpr uint32_t kContextMatchRecord = 12, kRecordCurrentSlot = 10;
    constexpr int16_t kFinalMode = 15;

    GuestFrame frame(20);  // r12, r13, pr, the swap flag at 0 and the second cell at 4
    if (load<int8_t>(kPendingRequest) != 0) {
        if (call_game<uint32_t>(kCardSyncStep, 6u) != 0) store<uint8_t>(kPendingRequest, 0);
        return;
    }
    call_game(kSoundFade, 127u);
    call_game(kReleaseChannel, 10u);
    call_game(kReleaseTable, 0u, 28695u);
    const uint32_t knockout = knockout_record();
    if (load<int8_t>(knockout + kKnockoutByte72) != kOpenCell &&
        load<int8_t>(session_record() + kSessionRound) == kFinalRound) {
        // Only the cell's team is set; its mark (the byte before) is whatever the stack holds, as in the original.
        store<uint8_t>(frame[5], load<int8_t>(knockout + kKnockoutByte73) == 0 ? 1 : 0);
        store<uint8_t>(load<uint32_t>(context.address + kContextMatchRecord) + kRecordCurrentSlot, 0);
        store<uint8_t>(knockout_record() + kKnockoutByte72, 0);
        call_game(kSetUpSides, knockout_record() + kKnockoutByte72, frame[4], frame[0], 0u);
        store<uint32_t>(kUndoRequest, 0);
        call_game(kStoreByteIfChanged, state_record(context), 2u);
        call_game(kReadStateBytes, state_record(context));
        call_game(kSelectSlot, 2u);
        store<int16_t>(match_state(context) + kStateMode, kFinalMode);
        set_state_timer(context, 45);
        return;
    }
    call_game(kReleaseSceneHandles);
    call_game(kAssetSlotUpdate, 25u);
    store<uint32_t>(kUndoRequest, 1);
    call_game(kSetPhase, 7u);
}

// engine_slot_pair_tail @0C09A95C: hud_sprite_layer_alloc_pair(side, 0), then hud_sprite_layer_alloc_slot(side, 0) as
// a tail call.
void match_kickoff_slot_sprites(uint32_t side) {
    constexpr uint32_t kAllocPair = 0x0C08C6EA, kAllocSlot = 0x0C08C646;
    {
        GuestFrame frame(8);   // pr and the side
        call_game(kAllocPair, side, 0u);
    }
    tail_call_game(kAllocSlot, side, 0u);
}

// Kickoff: clears the side's slot request, plays effects 282 and 283, begins the side's turn and continues into
// engine_slot_pair_tail(side) as a tail call.
void match_kickoff_side_turn(uint32_t side) {
    constexpr uint32_t kResetSlotRequest = 0x0C0CD2C0;   // player_reset_slot_request(side)
    constexpr uint32_t kPlayEffect2 = 0x0C11603E;        // snd_play_se_command_2(effect)
    constexpr uint32_t kBeginSideTurn = 0x0C0ABD80;      // match_begin_side_turn(side)
    constexpr uint32_t kSlotPairTail = 0x0C09A95C;       // engine_slot_pair_tail(side)
    {
        GuestFrame frame(8);   // r13 and pr
        call_game(kResetSlotRequest, side);
        call_game(kPlayEffect2, 282u);
        call_game(kPlayEffect2, 283u);
        call_game(kBeginSideTurn, side);
    }
    tail_call_game(kSlotPairTail, side);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C099F00, scene_match_end_table_jump, game::competition::match_end_dispatch)
VS2_GAME_FUNCTION(0x0C099F0E, scene_match_end_counter_bump, game::competition::match_end_counter_bump)
VS2_GAME_FUNCTION(0x0C099F60, scene_match_end_clock_play, game::competition::match_end_clock_play)
VS2_GAME_FUNCTION(0x0C099FF0, scene_match_end_marker_panel, game::competition::match_end_marker_panel)
VS2_GAME_FUNCTION(0x0C09A71C, scene_match_kickoff_side_turn, game::competition::match_kickoff_side_turn)
VS2_GAME_FUNCTION(0x0C09A0B8, scene_match_end_sides_release, game::competition::match_end_release_sides)
VS2_GAME_FUNCTION(0x0C09A95C, engine_slot_pair_tail, game::competition::match_kickoff_slot_sprites)
