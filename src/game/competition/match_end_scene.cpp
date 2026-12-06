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
