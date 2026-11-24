// The group stage state of the match scene (state 5, scene_group_stage_dispatch, handlers 0C1346B0 by the
// sub-state): 0 resets the stage's view (or resumes at sub-state 6), 1 advances to the next group with a match to
// show and starts the stage's music, 2 runs the side menu of the group tables, 3 prepares the next match.
//
// The group record (0C2DB3D8; layout in group_stage.cpp) adds, for these screens: +3 the group shown, +6..+8 and
// +10 view state cleared on entry, +12 which music plays (0, 1, or 2 = 1 after a first pass), +14 a resume flag.
#include <cstdint>

#include "abi.h"
#include "competition/scene_steps.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kResetMatchVars = 0x0C11904C;        // match_reset_vars(full)
constexpr uint32_t kScreenFadeReset = 0x0C08F618;       // screen_fade_reset()
constexpr uint32_t kAdvanceCounter = 0x0C08AE42;        // player_advance_wrapping_counter(record)
constexpr uint32_t kAdvanceCursor = 0x0C08AD80;         // group_advance_cursor(record) -> 0 at the end
constexpr uint32_t kSimulateMarked = 0x0C0895D2;        // group_simulate_marked(record)
constexpr uint32_t kDrawSideMenuRows = 0x0C08A440;      // hud_draw_side_menu_rows(record) -> 0 while it runs
constexpr uint32_t kPrepareMatch = 0x0C08AE74;          // group_prepare_match(record)

constexpr uint32_t kGroupNext = 0;      // s8: group whose matches are next
constexpr uint32_t kGroupRound = 1;     // s8: round, 0..2
constexpr uint32_t kGroupMatch = 2;     // s8: match within the round
constexpr uint32_t kGroupShown = 3;     // s8: the group on screen
constexpr uint32_t kGroupMusic = 12;    // s8
constexpr uint32_t kGroupResume = 14;   // u8: 1 = resume at sub-state 6
constexpr uint32_t kGroupCells = 15;    // 32 two-byte cells {mark, team code}, four per group
constexpr int32_t kCellCount = 32, kCellsPerGroup = 4;
constexpr int8_t kUnattendedMark = 'p';
constexpr int32_t kRounds = 3;

constexpr uint32_t kChannelA = 10, kChannelB = 11;   // the sound channels the screen loads

uint32_t group_byte(uint32_t offset) { return group_record() + offset; }

// Clears the view state bytes +6..+8 and the halfword +10.
void clear_view_state() {
    store<uint8_t>(group_byte(6), 0);
    store<uint8_t>(group_byte(7), 0);
    store<uint8_t>(group_byte(8), 0);
    store<uint16_t>(group_byte(10), 0);
}

}  // namespace

// Sub-state 0: normally moves on with the resume flag cleared, returning 0; with the resume flag set it clears it,
// resets the match variables and jumps to sub-state 6, returning that (what the original leaves in r0).
int32_t group_stage_begin(ContextPointer context) {
    const GuestFrame frame(4);   // the saved return address
    const uint32_t group = group_record();
    if (load<uint8_t>(group + kGroupResume) == 1) {
        store<uint8_t>(group + kGroupResume, 0);
        call_game(kResetMatchVars, 0u);
        return advance_substate(context, 6);
    }
    advance_substate(context, 1);
    store<uint8_t>(group_byte(kGroupResume), 0);
    return 0;
}

// Sub-state 1: resets the screen fade, advances the record's counter, clears the view state and shows the group of
// the first cell a human plays (the first not marked 'p'; group 0 when there is none). Before the last round it
// moves the cursor to the next match, simulating the unattended groups first when the round's matches are over,
// and shows the cursor's group. Then it plays the stage's music (first pass: assets 43, track 32; later: assets
// 42, track 32 and effect 207), moves on and ranks the tables, and places the panel cells (a tail call).
void group_stage_advance(ContextPointer context) {
    {
        const GuestFrame frame(16);   // r11..r13 and the return address
        call_game(kScreenFadeReset);
        call_game(kAdvanceCounter, group_record());
        clear_view_state();
        store<uint8_t>(group_byte(kGroupShown), 0);
        for (int32_t cell = 0;;) {
            if (load<int8_t>(group_byte(kGroupCells + 2 * static_cast<uint32_t>(cell))) != kUnattendedMark) {
                // math_div_int; the original then leaves the loop (its counter becomes the cell count).
                store<uint8_t>(group_byte(kGroupShown), static_cast<uint8_t>(game_div(cell, kCellsPerGroup)));
                break;
            }
            if (++cell >= kCellCount) break;
            loop_back_edge(0x0C0992F4);
        }
        if (load<int8_t>(group_byte(kGroupRound)) < kRounds) {
            if (load<int8_t>(group_byte(kGroupMatch)) == 0 || call_game<int32_t>(kAdvanceCursor, group_record()) == 0) {
                call_game(kSimulateMarked, group_record());
                call_game(kAdvanceCursor, group_record());
            }
            if (load<int8_t>(group_byte(kGroupRound)) < kRounds) {
                const uint32_t group = group_record();
                store<uint8_t>(group + kGroupShown, static_cast<uint8_t>(load<int8_t>(group + kGroupNext)));
            }
        }
        switch (load<int8_t>(group_byte(kGroupMusic))) {
            case 0:
                call_game(kAssetSlotUpdate, 43u);
                call_game(kLoadSound, 512u, kChannelB, 32u);
                call_game(kLoadSound, 484u, kChannelA, 4u);
                call_game(kPlayTrack, 32);
                break;
            case 2: store<uint8_t>(group_byte(kGroupMusic), 1); [[fallthrough]];
            case 1:
                call_game(kAssetSlotUpdate, 42u);
                call_game(kLoadSound, 514u, kChannelA, 32u);
                call_game(kLoadSound, 484u, kChannelB, 4u);
                call_game(kPlayTrack, 32);
                call_game(kPlayEffect, 207u);
                break;
            default: break;
        }
        advance_substate(context, 1);
        call_game(kRankStatColumns, group_record());
    }
    tail_call_game(kPlacePanelCells, 4u);
}

// Sub-state 2: runs the side menu of the group tables until it is done, then releases its assets. Before the last
// round it releases both sound channels and moves on to the next match. After it, it ranks the tables, clears
// the view state and the resume flag, skips sub-state 3, starts the final tables' assets and music (sound 485,
// track 33) and plays effect 197 (a tail call).
void group_stage_side_menu(ContextPointer context) {
    {
        const GuestFrame frame(12);   // r12, r13 and the return address
        if (call_game<int32_t>(kDrawSideMenuRows, group_record()) == 0) return;
        call_game(kReleaseGroup, 43u);
        call_game(kReleaseGroup, 42u);
        if (load<int8_t>(group_byte(kGroupRound)) < kRounds) {
            call_game(kReleaseChannel, kChannelA);
            call_game(kReleaseChannel, kChannelB);
            advance_substate(context, 1);
            return;
        }
        call_game(kRankStatColumns, group_record());
        clear_view_state();
        store<uint8_t>(group_byte(kGroupResume), 0);
        advance_substate(context, 2);
        call_game(kAssetSlotUpdate, 43u);
        call_game(kReleaseChannel, kChannelB);
        call_game(kLoadSound, 485u, kChannelB, 4u);
        call_game(kPlayTrack, 33);
    }
    tail_call_game(kPlayEffect, 197u);
}

// Sub-state 3: prepares the next group match and puts up its stadium board: board 4 with the round (1-based) for
// the first two rounds, then board 2 or 3 at random (20%), and ends the match setup as usual.
void group_stage_prepare_match(ContextPointer context) {
    const GuestFrame frame(12);   // r12, r13 and the return address
    call_game(kPrepareMatch, group_record());
    if (load<int8_t>(group_byte(kGroupRound)) < 2)
        show_stadium_board(context, 4, load<int8_t>(group_byte(kGroupRound)) + 1);
    else
        show_stadium_board(context, 20.0f > random_percent() ? 2 : 3, 0);
    finish_match_setup(context);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C09928C, scene_group_stage_reset_vars, game::competition::group_stage_begin)
VS2_GAME_FUNCTION(0x0C0992C2, scene_group_stage_advance, game::competition::group_stage_advance)
VS2_GAME_FUNCTION(0x0C099402, scene_group_stage_side_menu, game::competition::group_stage_side_menu)
VS2_GAME_FUNCTION(0x0C099492, scene_group_stage_prepare, game::competition::group_stage_prepare_match)
