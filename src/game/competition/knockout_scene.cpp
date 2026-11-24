// The knockout bracket's state of the match scene (state 6, scene_bracket_dispatch, handlers 0C134690 by the
// sub-state): 0 resets the screen's layers, 1 plays out the rounds no human takes part in and starts the round's
// music, 2 runs the bracket screen, 3 starts the round's match (or, past the final, leaves for the result).
//
// The knockout record (0C2DB094) keeps the round at +3 (0..4, 4 the final) and its first byte indexes the
// per-team table at 0C25B738 the board line comes from in some rounds.
#include <cstdint>

#include "abi.h"
#include "competition/scene_steps.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kPlayUnattendedRounds = 0x0C086D2A;   // competition_play_unattended_rounds(record)
constexpr uint32_t kRunBracketScreen = 0x0C087DA2;       // bracket_screen_run(record) -> 1 when done
constexpr uint32_t kStartRoundMatch = 0x0C087E2C;        // competition_start_round_match(record)
constexpr uint32_t kStoreByteIfChanged = 0x0C0F9532;     // util_store_byte_if_changed(state record, value)

constexpr uint32_t kKnockoutRound = 3;     // s8: 0..4, 4 the final
constexpr uint32_t kKnockoutTeam = 0;      // s8: index into kTeamBoardLines
constexpr uint32_t kKnockoutByte7 = 7;     // u8, cleared when the rounds are played
constexpr uint32_t kKnockoutWord8 = 8;     // u16, cleared with it
constexpr uint32_t kTeamBoardLines = 0x0C25B738;   // s8 per team: the board line shown for it
constexpr uint32_t kSessionTeams = 1;      // s8 of the session record, tested for 16 and 8 here
constexpr int32_t kModeSecondKnockout = 12;
constexpr int32_t kFinalRound = 4;

constexpr uint32_t kChannelA = 10, kChannelB = 11;   // the sound channels the screen loads

// The knockout screen's asset group: 30 in match mode 12, 61 in mode 2.
uint32_t knockout_asset_group(ContextPointer context) { return match_mode(context) == kModeSecondKnockout ? 30u : 61u; }

// A team's own board line (an entry of kTeamBoardLines), stored directly instead of a stadium board's.
void store_team_board_line(ContextPointer context, uint32_t team) {
    call_game(kStoreByteIfChanged, state_record(context),
              static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kTeamBoardLines + team))));
}

}  // namespace

// Sub-state 0: clears the sprite layers, re-initialises the six layer slots and updates the screen's assets.
// Returns the new sub-state (what the original leaves in r0).
int32_t reset_knockout_screen(ContextPointer context) {
    const GuestFrame frame(4);   // the saved return address
    call_game(kClearLayerFlagsThunk);
    call_game(kResetLayers);
    call_game(kAssetSlotUpdate, knockout_asset_group(context));
    return advance_substate(context, 1);
}

// Sub-state 1: plays out the rounds no human takes part in, loads the round's commentary and music and plays its
// track (by the round: 36 for the first two, 37, 38, and 39 for the final), then clears the record's +7/+8.
// competition_play_unattended_rounds reads r7 and fr8 as they arrive here (its read_slot_pairs fallback and
// match_resolve_contest's factor), and the original leaves both alone. Returns the new sub-state.
int32_t play_knockout_rounds(ContextPointer context) {
    const GuestFrame frame(20);   // r10..r13 and the return address
    call_game(kPlayUnattendedRounds, knockout_record());
    struct RoundSounds {
        uint32_t soundA, soundB;   // for channels A and B
        int32_t track;
    };
    RoundSounds sounds;
    switch (load<int8_t>(knockout_record() + kKnockoutRound)) {
        case 0:
        case 1: sounds = {508, 488, 36}; break;
        case 2: sounds = {508, 489, 37}; break;
        case 3: sounds = {515, 490, 38}; break;
        default: sounds = {508, 491, 39}; break;
    }
    call_game(kLoadSound, sounds.soundA, kChannelA, 32u);
    call_game(kLoadSound, sounds.soundB, kChannelB, 4u);
    call_game(kPlayTrack, sounds.track);
    store<uint8_t>(knockout_record() + kKnockoutByte7, 0);
    store<uint16_t>(knockout_record() + kKnockoutWord8, 0);
    return advance_substate(context, 1);
}

// Sub-state 2: runs the bracket screen until it reports it is done. Returns 0 while it runs, then the new sub-state.
int32_t run_knockout_screen(ContextPointer context) {
    const GuestFrame frame(4);
    if (call_game<int32_t>(kRunBracketScreen, knockout_record()) == 0) return 0;
    return advance_substate(context, 1);
}

// Sub-state 3: releases the screen's assets and both sound channels. Past the final (round above 4) it selects
// slot 13 (mode 12) or 15 (a tail call). Otherwise it starts the round's match and puts up the stadium board line
// of the round, which depends on the mode, the session's team count and the round; some lines are a 30% or
// 80% chance (rand_float_abs) between two boards, two are the team's own line from 0C25B738. Then the match
// setup ends as usual (player state bytes, slot 2, 45 frames).
//
// competition_start_round_match reads a fourth argument (r7) only for a round byte outside 0..4; the original
// passes on what snd_channel_release left in r7, and so does this call, which sets r4 alone.
void start_knockout_round(ContextPointer context) {
    {
        const GuestFrame frame(28);   // r10..r13, fr14, fr15 and the return address
        call_game(kReleaseGroup, knockout_asset_group(context));
        call_game(kReleaseChannel, kChannelA);
        call_game(kReleaseChannel, kChannelB);
        const uint32_t record = knockout_record();
        if (load<int8_t>(record + kKnockoutRound) <= kFinalRound) {
            call_game(kStartRoundMatch, record);
            const uint32_t round_record = knockout_record();
            const int8_t round = load<int8_t>(round_record + kKnockoutRound);
            if (match_mode(context) == kModeSecondKnockout && load<int8_t>(session_record() + kSessionTeams) == 16) {
                switch (round) {
                    case 0: show_stadium_board(context, 30.0f > random_percent() ? 2 : 3, 0); break;
                    case 1: show_stadium_board(context, 2, 0); break;
                    case 2:
                        store_team_board_line(context, signed_index(load<int8_t>(round_record + kKnockoutTeam)));
                        break;
                    case 3: store_team_board_line(context, 0); break;
                    case 4: show_stadium_board(context, 0, 1); break;
                    default: show_stadium_board(context, 3, 0); break;
                }
            } else if (load<int8_t>(session_record() + kSessionTeams) == 8) {
                switch (round) {
                    case 1: show_stadium_board(context, 80.0f > random_percent() ? 3 : 4, 0); break;
                    case 2: show_stadium_board(context, 2, load<int8_t>(round_record + kKnockoutTeam) + 1); break;
                    case 3: show_stadium_board(context, 2, 3); break;
                    case 4: show_stadium_board(context, 1, 1); break;
                    default: show_stadium_board(context, 3, 0); break;
                }
            } else {
                switch (round) {
                    case 2:
                    case 3: show_stadium_board(context, 80.0f > random_percent() ? 3 : 4, 0); break;
                    case 4: show_stadium_board(context, 1, 1); break;
                    default: show_stadium_board(context, 3, 0); break;
                }
            }
            finish_match_setup(context);
            return;
        }
    }
    tail_call_game(kSelectSlot, match_mode(context) == kModeSecondKnockout ? 13u : 15u);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C098B24, scene_bracket_reset_slots, game::competition::reset_knockout_screen)
VS2_GAME_FUNCTION(0x0C098B52, scene_bracket_play_rounds, game::competition::play_knockout_rounds)
VS2_GAME_FUNCTION(0x0C098C48, scene_bracket_run_screen, game::competition::run_knockout_screen)
VS2_GAME_FUNCTION(0x0C098C64, scene_bracket_start_round, game::competition::start_knockout_round)
