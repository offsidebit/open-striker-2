// The knockout bracket screen. Its record is the slot record of bracket_draw.cpp: the match being played (+0) and
// the match shown (+1) as indexes into their round, the round being played (+3) and the round shown (+4), a byte
// saying whether the confirming button came alone (+6), the screen step (+7) and a frame counter (+8, a halfword).
// The screen replays the rounds from the shown position up to the one being played - each match's winner moving on
// in the bracket over 160 frames - and then waits for button 4; the button also skips the replay.
#include <cstddef>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "sound/functions.h"

namespace vs2::game::competition {
namespace {

// assigns the match sides and draws the bracket

// The record's pair tables (4-byte entries of two 2-byte cells {mark, team code}) per round.
constexpr uint32_t kRoundTables[] = {offsetof(Knockout, firstRound), offsetof(Knockout, quarterFinals),
                                     offsetof(Knockout, semiFinals), offsetof(Knockout, final)};
constexpr uint32_t kEntryBytes = 4, kCellBytes = 2, kTeamCode = offsetof(TeamCell, team);
constexpr int8_t kMark = 112;  // 'p'
constexpr int8_t kFinalRound = 4, kRoundAfterFinal = 4, kMarkedRound = 3;
constexpr int8_t kStepPlaying = 1, kStepDone = 2;
constexpr int16_t kDoneFrame = -100;
constexpr int16_t kAdvanceFrames = 160;
constexpr int32_t kFirstRoundMatches = 8;  // halved each round

// The match context and the session record.
constexpr uint32_t kControlRecord = 12, kControlSide = 10;
constexpr uint32_t kPadPressed = 0x44, kPadHeld = 0x3C;
constexpr uint32_t kButton4 = 0x4, kBlockingButtons = 1795;  // 0x703
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSessionMode = 2, kSessionTeams = 1;  // signed bytes
constexpr int8_t kSharedMode = 1;  // above it, the screen reads side 2
constexpr int32_t kSharedSide = 2;
constexpr int8_t kFourTeams = 4, kEightTeams = 8;
constexpr uint32_t kLayoutSixteen = 0x0C192B60, kLayoutEight = 0x0C192B80, kLayoutFour = 0x0C192BA0;

constexpr uint32_t kCloseSoundA = 286, kCloseSoundB = 285;


// The fade at the end of the screen.
constexpr uint32_t kFadeSprite = 17856;
constexpr int16_t kFadeStart = 60, kScreenEnd = 100;
constexpr float kFadeX = -8.0f, kFadeY = -8.0f, kFadeScaleX = 82.0f, kFadeScaleY = 62.0f;
constexpr float kFadeFrames = 40.0f;
constexpr float kFadeDepth = 0x1.003ee8p-9f;  // 0.001955 (0x3B001F74)

int32_t s8(uint32_t address) { return load<int8_t>(address); }

// Buttons that answer the screen: button 4 free of the side's pad (input_button_4_free), with the two close sounds.
bool button_4_confirmed(uint32_t side) {
    if (static_cast<uint32_t>(call::input_button_4_free(side)) == 0) return false;
    call::snd_play_se_command_2(kCloseSoundA);
    call::snd_play_se_command_2(kCloseSoundB);
    return true;
}

}  // namespace

// bracket_screen_step @0C0876D0(record): one frame of the bracket screen's replay. It draws the bracket (bracket_screen_draw) and:
//   * at the played position (round and match): past the final it marks the screen done (step 2, frame -100);
//     otherwise it waits for button 4, then records whether the button came alone (+6 = 0 when button 4 was pressed
//     with none of 0x703 held, else 1) and moves to step 1;
//   * elsewhere it draws the shown match's winner moving on (0C0891A8 with the round, the winner's cell index -
//     the first cell when the next round's slot has its team code - the frame counter and the layout for the
//     session's number of teams), counts the frame and, after 160 frames, moves to the next match (the next round
//     after the round's last; round 3 is skipped when both its cells are marked); button 4 jumps to the played
//     position.
// The cells come from the pair tables of rounds 0..2 and of the final (round 4); round 3 draws nothing.
void step_bracket_screen(uint32_t record, ContextPointer context) {
    int32_t side = s8(load<uint32_t>(context.address + kControlRecord) + kControlSide);
    if (s8(load<uint32_t>(kSessionRecordPointer) + kSessionMode) > kSharedMode) side = kSharedSide;
    const uint32_t pad = static_cast<uint32_t>(side);
    call::side_controller_class(pad);
    call::bracket_screen_draw(record);

    Knockout& bracket = in_game_memory<Knockout>(record);
    const bool atPlayedPosition =
        bracket.roundShown == bracket.roundPlayed && bracket.matchPlayed == bracket.matchShown;
    if (atPlayedPosition) {
        if (bracket.roundShown > kRoundAfterFinal) {
            bracket.screenStep = kStepDone;
            bracket.frame = kDoneFrame;
            return;
        }
        if (!button_4_confirmed(pad)) return;
        // The pad words are tested unshifted (side 0's bits) whatever the side, as in the original.
        const bool alone = (load<uint32_t>(context.address + kPadPressed) & kButton4) != 0 &&
                           (load<uint32_t>(context.address + kPadHeld) & kBlockingButtons) == 0;
        bracket.byte6 = alone ? 0 : 1;
        bracket.screenStep = kStepPlaying;
        bracket.frame = 0;
        return;
    }

    // The shown match's entry and the slot of the next round its winner moves to; not used for round 3, and no round
    // is negative.
    uint32_t entry = record, slot = record;
    const int32_t round = bracket.roundShown;
    if (round >= 0 && round < 3) {
        const int32_t match = bracket.matchShown;
        entry = record + kRoundTables[round] + kEntryBytes * static_cast<uint32_t>(match);
        slot = record + kRoundTables[round + 1] + kEntryBytes * static_cast<uint32_t>(match / 2) +
               kCellBytes * static_cast<uint32_t>(match % 2);
    }
    if (bracket.roundShown == kFinalRound) {
        entry = address_of(bracket) + offsetof(Knockout, final);
        slot = address_of(bracket) + offsetof(Knockout, champion);
    }
    // The layout table for the session's number of teams.
    const uint32_t session = load<uint32_t>(kSessionRecordPointer);
    const auto layout = [session] {
        const int32_t teams = s8(session + kSessionTeams);
        if (teams == kFourTeams) return kLayoutFour;
        if (teams == kEightTeams) return kLayoutEight;
        return kLayoutSixteen;
    };
    const auto first_cell_won = [&] { return s8(entry + kTeamCode) == s8(slot + kTeamCode); };
    if (bracket.roundShown < 3) {
        const uint32_t drawLayout = layout();
        const uint32_t winner = first_cell_won() ? 0u : 1u;
        const uint32_t cell = 2 * static_cast<uint32_t>(bracket.matchShown) + winner;
        call::bracket_draw_winner_path(static_cast<uint32_t>(bracket.roundShown), cell,
                  static_cast<uint32_t>(static_cast<int32_t>(bracket.frame)), drawLayout);
    } else if (bracket.roundShown == kFinalRound) {
        const uint32_t drawLayout = layout();
        const uint32_t winner = first_cell_won() ? 0u : 1u;
        call::bracket_draw_winner_path(static_cast<uint32_t>(bracket.roundShown - 1), winner,
                  static_cast<uint32_t>(static_cast<int32_t>(bracket.frame)), drawLayout);
    }

    bracket.frame = static_cast<int16_t>(bracket.frame + 1);
    if (bracket.frame > kAdvanceFrames) {
        bracket.frame = 0;
        bracket.matchShown = static_cast<int8_t>(bracket.matchShown + 1);
        // The round's match count, 8 >> round (the original's shad; on a positive value the logical shift agrees).
        const uint32_t matches = logical_shift(kFirstRoundMatches, static_cast<uint32_t>(-bracket.roundShown));
        if (bracket.matchShown >= static_cast<int32_t>(matches)) {
            bracket.matchShown = 0;
            bracket.roundShown = static_cast<int8_t>(bracket.roundShown + 1);
        }
        if (bracket.roundShown == kMarkedRound && bracket.thirdPlaceMatch[0].mark == kMark &&
            bracket.thirdPlaceMatch[1].mark == kMark) {
            bracket.roundShown = static_cast<int8_t>(bracket.roundShown + 1);
        }
    }
    if (!button_4_confirmed(pad)) return;
    bracket.roundShown = bracket.roundPlayed;
    bracket.matchShown = bracket.matchPlayed;
    bracket.frame = 0;
}

// bracket_screen_run @0C087DA2(record): the bracket screen, by its step (+7): step 0 replays the rounds
// (step_bracket_screen) and returns 0; step 1 continues in the step at 0C087A14 (a jump, after the
// original restored its frame) and returns what it returns; any other step draws the bracket, fades the screen out
// from frame 61 over 40 frames and returns 1 once the frame counter passes 100.
int32_t run_bracket_screen(uint32_t record) {
    {
        const SavedCalleeSavedFloats savedFloats;  // the original saves and restores fr15
        call::sprite_layer_clear_flags_all();
        call::hud_place_panel_cells(4u);
        Knockout& bracket = in_game_memory<Knockout>(record);
        const int32_t step = static_cast<int8_t>(bracket.screenStep);
        if (step == 0) {
            call::bracket_screen_step(record);
            return 0;
        }
        if (step != kStepPlaying) {
            call::bracket_screen_draw(record);
            if (bracket.frame > kFadeStart) {
                const float opacity = static_cast<float>(bracket.frame - kFadeStart) / kFadeFrames;
                call::hud_draw_sprite_alpha(kFadeSprite, kFadeX, kFadeY, kFadeScaleX, kFadeScaleY, kFadeDepth, opacity);
            }
            bracket.frame = static_cast<int16_t>(bracket.frame + 1);
            return bracket.frame > kScreenEnd ? 1 : 0;
        }
    }
    return call::bracket_screen_select_panel.tail(record);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0876D0, bracket_screen_step, game::competition::step_bracket_screen)
VS2_GAME_FUNCTION(0x0C087DA2, bracket_screen_run, game::competition::run_bracket_screen)
