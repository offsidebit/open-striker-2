// The knockout bracket screen. Its record is the slot record of bracket_draw.cpp: the match being played (+0) and
// the match shown (+1) as indexes into their round, the round being played (+3) and the round shown (+4), a byte
// saying whether the confirming button came alone (+6), the screen step (+7) and a frame counter (+8, a halfword).
// The screen replays the rounds from the shown position up to the one being played - each match's winner moving on
// in the bracket over 160 frames - and then waits for button 4; the button also skips the replay.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kDrawBracket = 0x0C086DBC;          // sub_0c086dbc(record): draws the bracket as shown
constexpr uint32_t kDrawAdvance = 0x0C0891A8;          // sub_0c0891a8(round, cell, frame, layout): a winner moving on
constexpr uint32_t kButton4Free = 0x0C1157E0;          // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_a(sound)
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;      // sprite_layer_clear_flags_all()
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;      // hud_place_panel_cells(count)
constexpr uint32_t kStepReplay = 0x0C0876D0;             // step_bracket_screen(record)
constexpr uint32_t kStepMatchStart = 0x0C087A14;       // unnamed step entered by a jump: reads the shown slot pairs,
                                                       // assigns the match sides and draws the bracket
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)

// The record.
constexpr uint32_t kPlayedMatch = 0, kShownMatch = 1, kPlayedRound = 3, kShownRound = 4;
constexpr uint32_t kButtonNotAlone = 6, kStep = 7, kFrame = 8;
// Its pair tables (4-byte entries of two 2-byte cells {mark, team code}) per round, and the final at +68 with the
// champion's cell at +72; +74 and +76 are the marks of the two cells of the single entry read in round 3.
constexpr uint32_t kRoundTables[] = {12, 44, 60, 68};
constexpr uint32_t kFinalEntry = 68, kChampion = 72, kLastPairFirstMark = 74, kLastPairSecondMark = 76;
constexpr uint32_t kEntryBytes = 4, kCellBytes = 2, kTeamCode = 1;
constexpr int8_t kMark = 112;   // 'p'
constexpr int8_t kFinalRound = 4, kRoundAfterFinal = 4, kMarkedRound = 3;
constexpr int8_t kStepPlaying = 1, kStepDone = 2;
constexpr int16_t kDoneFrame = -100;
constexpr int16_t kAdvanceFrames = 160;
constexpr int32_t kFirstRoundMatches = 8;               // halved each round

// The match context and the session record.
constexpr uint32_t kControlRecord = 12, kControlSide = 10;
constexpr uint32_t kPadPressed = 0x44, kPadHeld = 0x3C;
constexpr uint32_t kButton4 = 0x4, kBlockingButtons = 1795;   // 0x703
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSessionMode = 2, kSessionTeams = 1;       // signed bytes
constexpr int8_t kSharedMode = 1;                             // above it, the screen reads side 2
constexpr int32_t kSharedSide = 2;
constexpr int8_t kFourTeams = 4, kEightTeams = 8;
constexpr uint32_t kLayoutSixteen = 0x0C192B60, kLayoutEight = 0x0C192B80, kLayoutFour = 0x0C192BA0;

constexpr uint32_t kCloseSoundA = 286, kCloseSoundB = 285;

constexpr uint32_t kStepFrameBytes = 32;               // r8..r13, the return address and one local word
constexpr uint32_t kLayoutLocal = 0;                   // that local: the default layout (see below)
constexpr uint32_t kScreenFrameBytes = 12;             // r13, fr15 and the return address

// The fade at the end of the screen.
constexpr uint32_t kFadeSprite = 17856;
constexpr int16_t kFadeStart = 60, kScreenEnd = 100;
constexpr float kFadeX = -8.0f, kFadeY = -8.0f, kFadeScaleX = 82.0f, kFadeScaleY = 62.0f;
constexpr float kFadeFrames = 40.0f;
constexpr float kFadeDepth = 0x1.003ee8p-9f;           // 0.001955 (0x3B001F74)

int32_t s8(uint32_t address) { return load<int8_t>(address); }
void set_s8(uint32_t address, int32_t value) { store<int8_t>(address, static_cast<int8_t>(value)); }

// Buttons that answer the screen: button 4 free of the side's pad (input_button_4_free), with the two close sounds.
bool button_4_confirmed(uint32_t side) {
    if (call_game<uint32_t>(kButton4Free, side) == 0) return false;
    call_game(kPlaySound, kCloseSoundA);
    call_game(kPlaySound, kCloseSoundB);
    return true;
}

}  // namespace

// bracket_screen_step @0C0876D0(record): one frame of the bracket screen's replay. It draws the bracket (sub_0c086dbc) and:
//   * at the played position (round and match): past the final it marks the screen done (step 2, frame -100);
//     otherwise it waits for button 4, then records whether the button came alone (+6 = 0 when button 4 was pressed
//     with none of 0x703 held, else 1) and moves to step 1;
//   * elsewhere it draws the shown match's winner moving on (sub_0c0891a8 with the round, the winner's cell index -
//     the first cell when the next round's slot has its team code - the frame counter and the layout for the
//     session's number of teams), counts the frame and, after 160 frames, moves to the next match (the next round
//     after the round's last; round 3 is skipped when both its cells are marked); button 4 jumps to the played
//     position.
// The cells come from the pair tables of rounds 0..2 and of the final (round 4); a negative round reads the two
// addresses sub_0c086dbc left in its scratch registers, as the original does, and round 3 draws nothing.
void step_bracket_screen(uint32_t record, ContextPointer context) {
    const GuestFrame frame(kStepFrameBytes);
    int32_t side = s8(load<uint32_t>(context.address + kControlRecord) + kControlSide);
    if (s8(load<uint32_t>(kSessionRecordPointer) + kSessionMode) > kSharedMode) side = kSharedSide;
    const uint32_t pad = static_cast<uint32_t>(side);
    call_game(kSideControllerClass, pad);
    call_game(kDrawBracket, record);
    // What sub_0c086dbc leaves in r4 and r5: the original's entry and slot when the round has no table.
    uint32_t entry = g_cpu.r[4], slot = g_cpu.r[5];

    const bool atPlayedPosition = s8(record + kShownRound) == s8(record + kPlayedRound) &&
                                  s8(record + kPlayedMatch) == s8(record + kShownMatch);
    if (atPlayedPosition) {
        if (s8(record + kShownRound) > kRoundAfterFinal) {
            set_s8(record + kStep, kStepDone);
            store<int16_t>(record + kFrame, kDoneFrame);
            return;
        }
        if (!button_4_confirmed(pad)) return;
        // The pad words are tested unshifted (side 0's bits) whatever the side, as in the original.
        const bool alone = (load<uint32_t>(context.address + kPadPressed) & kButton4) != 0 &&
                           (load<uint32_t>(context.address + kPadHeld) & kBlockingButtons) == 0;
        set_s8(record + kButtonNotAlone, alone ? 0 : 1);
        set_s8(record + kStep, kStepPlaying);
        store<int16_t>(record + kFrame, 0);
        return;
    }

    // The shown match's entry and the slot of the next round its winner moves to.
    const int32_t round = s8(record + kShownRound);
    if (round >= 0 && round < 3) {
        const int32_t match = s8(record + kShownMatch);
        entry = record + kRoundTables[round] + kEntryBytes * static_cast<uint32_t>(match);
        slot = record + kRoundTables[round + 1] + kEntryBytes * static_cast<uint32_t>(match / 2) +
               kCellBytes * static_cast<uint32_t>(match % 2);
    }
    if (s8(record + kShownRound) == kFinalRound) {
        entry = record + kFinalEntry;
        slot = record + kChampion;
    }
    // The layout table for the session's number of teams; the default one is kept in the frame's local word, where
    // the original keeps it while sub_0c0891a8 runs.
    const uint32_t session = load<uint32_t>(kSessionRecordPointer);
    store<uint32_t>(frame[kLayoutLocal], kLayoutSixteen);
    const auto layout = [session, &frame] {
        const int32_t teams = s8(session + kSessionTeams);
        if (teams == kFourTeams) return kLayoutFour;
        if (teams == kEightTeams) return kLayoutEight;
        return load<uint32_t>(frame[kLayoutLocal]);
    };
    const auto first_cell_won = [&] { return s8(entry + kTeamCode) == s8(slot + kTeamCode); };
    if (s8(record + kShownRound) < 3) {
        const uint32_t drawLayout = layout();
        const uint32_t winner = first_cell_won() ? 0u : 1u;
        const uint32_t cell = 2 * static_cast<uint32_t>(s8(record + kShownMatch)) + winner;
        call_game(kDrawAdvance, static_cast<uint32_t>(s8(record + kShownRound)), cell,
                  static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kFrame))), drawLayout);
    } else if (s8(record + kShownRound) == kFinalRound) {
        const uint32_t drawLayout = layout();
        const uint32_t winner = first_cell_won() ? 0u : 1u;
        call_game(kDrawAdvance, static_cast<uint32_t>(s8(record + kShownRound) - 1), winner,
                  static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kFrame))), drawLayout);
    }

    store<int16_t>(record + kFrame, static_cast<int16_t>(load<int16_t>(record + kFrame) + 1));
    if (load<int16_t>(record + kFrame) > kAdvanceFrames) {
        store<int16_t>(record + kFrame, 0);
        set_s8(record + kShownMatch, s8(record + kShownMatch) + 1);
        // The round's match count, 8 >> round (the original's shad; on a positive value the logical shift agrees).
        const uint32_t matches = logical_shift(kFirstRoundMatches, static_cast<uint32_t>(-s8(record + kShownRound)));
        if (s8(record + kShownMatch) >= static_cast<int32_t>(matches)) {
            set_s8(record + kShownMatch, 0);
            set_s8(record + kShownRound, s8(record + kShownRound) + 1);
        }
        if (s8(record + kShownRound) == kMarkedRound && s8(record + kLastPairFirstMark) == kMark &&
            s8(record + kLastPairSecondMark) == kMark) {
            set_s8(record + kShownRound, s8(record + kShownRound) + 1);
        }
    }
    if (!button_4_confirmed(pad)) return;
    set_s8(record + kShownRound, s8(record + kPlayedRound));
    set_s8(record + kShownMatch, s8(record + kPlayedMatch));
    store<int16_t>(record + kFrame, 0);
}

// bracket_screen_run @0C087DA2(record): the bracket screen, by its step (+7): step 0 replays the rounds
// (step_bracket_screen) and returns 0; step 1 continues in the step at 0C087A14 (a jump, after the
// original restored its frame) and returns what it returns; any other step draws the bracket, fades the screen out
// from frame 61 over 40 frames and returns 1 once the frame counter passes 100.
int32_t run_bracket_screen(uint32_t record) {
    {
        const SavedCalleeSavedFloats savedFloats;   // the original saves and restores fr15
        const GuestFrame frame(kScreenFrameBytes);
        call_game(kClearLayerFlags);
        call_game(kPlacePanelCells, 4u);
        const int32_t step = s8(record + kStep);
        if (step == 0) {
            call_game(kStepReplay, record);
            return 0;
        }
        if (step != kStepPlaying) {
            call_game(kDrawBracket, record);
            if (load<int16_t>(record + kFrame) > kFadeStart) {
                const float opacity = static_cast<float>(load<int16_t>(record + kFrame) - kFadeStart) / kFadeFrames;
                call_game(kDrawSpriteAlpha, kFadeSprite, kFadeX, kFadeY, kFadeScaleX, kFadeScaleY, kFadeDepth,
                          opacity);
            }
            store<int16_t>(record + kFrame, static_cast<int16_t>(load<int16_t>(record + kFrame) + 1));
            return load<int16_t>(record + kFrame) > kScreenEnd ? 1 : 0;
        }
    }
    // The step at 0C087A14 passes r7 on to read_slot_pairs without setting it: on this path it is what
    // hud_place_panel_cells left there, so nothing between that call and this jump may write the integer registers.
    return tail_call_game<int32_t>(kStepMatchStart, record);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0876D0, bracket_screen_step, game::competition::step_bracket_screen)
VS2_GAME_FUNCTION(0x0C087DA2, bracket_screen_run, game::competition::run_bracket_screen)