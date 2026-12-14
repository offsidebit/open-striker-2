// The session (league) states of the match scene: state 7 (scene_bracket_dispatch_table_jump, handlers 0C134680)
// opens the session's slot screen, state 8 (scene_match_intro_dispatch_table, handlers 0C1346CC) plays out the
// session's unattended matches, ranks the table and sets up the next match. Both dispatchers are in
// gfx/scene_state_dispatch.cpp.
//
// The session record (*0C2DA628) is laid out like the other competition records (hud/head_to_head_results.cpp):
// s8 team count at +1, the current pairing's s16 index at +10 into the byte pairs at +4580, the head-to-head table
// of 3-byte cells {goals for, goals against, result} at +17 (117 bytes a row), per team a byte pair {mark, team code}
// at +6064 (mark 'p': nobody plays this team) and the ranking, team indices best first, at +6182.
#include <cstdint>

#include "abi.h"
#include "competition/scene_steps.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

using namespace scene_steps;

constexpr uint32_t kResetMatchVars = 0x0C11904C;        // match_reset_vars(keep)
constexpr uint32_t kCueCommand = 0x0C115F88;            // snd_cue_cmd_12(argument)
constexpr uint32_t kSimulateMatch = 0x0C085368;         // group_simulate_match(first, second, result, other)
constexpr uint32_t kRankDescending = 0x0C084988;        // rank_words_descending(values, ranks, count)
constexpr uint32_t kMatchSetupScreen = 0x0C081DE8;      // hud_match_setup_screen(record) -> nonzero when done

// The slot record of state 7 and the pointer the slot screen reads it through.
constexpr uint32_t kSlotRecord = 0x0C2DA62C;
constexpr uint32_t kSlotRecordPointer = 0x0C2DAFA0;

constexpr uint32_t kTeams = 1, kPairIndex = 10, kPairs = 4580;
constexpr uint32_t kCells = 17, kRowBytes = 117, kCellBytes = 3, kResult = 2;
constexpr uint32_t kMarks = 6064, kRanking = 6182;
constexpr int8_t kUnattended = 'p';

// Result codes of a cell: won, won on penalties, won the shoot-out / lost, ...; 3 is a draw.
constexpr int32_t kWin = 1, kShootoutWin = 6, kPkWin = 4, kLoss = 2, kShootoutLoss = 7, kPkLoss = 5, kDraw = 3;

int32_t team_count(uint32_t record) { return load<int8_t>(record + kTeams); }
uint32_t cell_row(uint32_t record, int32_t team) {
    return record + kCells + multiply_32(static_cast<uint32_t>(team), kRowBytes);
}
uint32_t pair_address(uint32_t record) {
    return record + kPairs + 2 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kPairIndex)));
}
int32_t mark(uint32_t record, int32_t team) {
    return load<int8_t>(record + kMarks + 2 * static_cast<uint32_t>(team));
}

// The number of pairings of a round robin of the session record's teams: n (n - 1) / 2, the product through MACL
// and halved rounding towards zero as the originals do.
int32_t pairing_count() {
    const int32_t teams = team_count(session_record());
    const int32_t product = static_cast<int32_t>(
        multiply_32(static_cast<uint32_t>(teams), static_cast<uint32_t>(teams - 1)));
    return (product + (product < 0 ? 1 : 0)) >> 1;
}

bool is_win(int32_t code) { return code == kWin || code == kShootoutWin || code == kPkWin; }
bool is_loss(int32_t code) { return code == kLoss || code == kShootoutLoss || code == kPkLoss; }

}  // namespace

// hud_advance_pair_index @0C0837B8: clears the bytes +2..+6 of the slot record.
void clear_slot_bytes(uint32_t record) {
    for (uint32_t byte = record + 2;;) {
        store<uint8_t>(byte, 0);
        ++byte;
        if (byte >= record + 7) break;
        loop_back_edge(0x0C0837BE);
    }
}

// team_select_clear_flag_4 @0C07FB0C: clears the byte at +4 of the record.
void clear_record_byte_4(uint32_t record) { store<uint8_t>(record + 4, 0); }

// hud_store_record_words_8_4 @0C0844FA: the results of the current pairing's two teams against every team counted
// together: wins (also on penalties or in the shoot-out) minus losses.
int32_t pairing_win_balance(uint32_t record) {
    const uint32_t pair = pair_address(record);
    const uint32_t first = record + kCells + static_cast<uint32_t>(load<int8_t>(pair)) * kRowBytes;
    const uint32_t second = record + kCells + static_cast<uint32_t>(load<int8_t>(pair + 1)) * kRowBytes;
    int32_t wins = 0, losses = 0;
    for (int32_t team = 0; team < team_count(record); ++team) {
        if (team != 0) loop_back_edge(0x0C084530);
        const uint32_t cell = kCellBytes * static_cast<uint32_t>(team) + kResult;
        for (const uint32_t row : {first, second}) {
            const int32_t code = load<int8_t>(row + cell);
            if (is_win(code))
                ++wins;
            else if (is_loss(code))
                ++losses;
        }
    }
    return wins - losses;
}

// hud_group_simulate_step @0C0834CE: while the session's pairing index (of the session record - the original tests
// that one, not its argument) is below the number of pairings and both teams of the argument's current pairing are
// marked 'p', simulates the pairing into both head-to-head cells and moves the argument's index on. MACL is saved
// and restored.
void simulate_unattended_pairings(uint32_t record) {
    const SavedMacl savedMacl;
    const GuestFrame frame(40);   // r8..r13, pr, MACL and two local words
    for (bool first = true;; first = false) {
        const int32_t played = load<int16_t>(session_record() + kPairIndex);
        if (played >= pairing_count()) return;
        const uint32_t pair = pair_address(record);
        if (mark(record, load<int8_t>(pair)) != kUnattended || mark(record, load<int8_t>(pair + 1)) != kUnattended)
            return;
        if (!first) loop_back_edge(0x0C083504);
        const int32_t a = load<int8_t>(pair), b = load<int8_t>(pair + 1);
        const uint32_t rowB = cell_row(record, b), rowA = cell_row(record, a);   // MACL ends with row A
        store<uint32_t>(frame[0], record + kCells);
        store<uint32_t>(frame[4], record + kMarks);
        const uint32_t teamA = static_cast<uint32_t>(load<int8_t>(record + kMarks + 2 * static_cast<uint32_t>(a) + 1));
        const uint32_t teamB = static_cast<uint32_t>(load<int8_t>(record + kMarks + 2 * static_cast<uint32_t>(b) + 1));
        call_game(kSimulateMatch, teamA, teamB, rowA + kCellBytes * static_cast<uint32_t>(b),
                  rowB + kCellBytes * static_cast<uint32_t>(a));
        store<int16_t>(record + kPairIndex, static_cast<int16_t>(load<int16_t>(record + kPairIndex) + 1));
    }
}

// hud_rank_entries_descending @0C083DA0: ranks the session table. Per team: points (3 a win, 2 a shoot-out win, 1 a
// draw or a penalty win), goals for, goal difference and the mark byte; each column is ranked (rank_words_descending,
// 0 the best), the ranks combine into one score (points first, then goal difference, goals for, mark) which is ranked
// again, and the teams in rank order go to the ranking bytes at +6182. The columns live in the original's 1256-byte
// stack frame, which the ranking routine reads. MACL is saved and restored.
void rank_session_table(uint32_t record) {
    constexpr uint32_t kColumnBytes = 156;   // 39 words: one per team
    constexpr uint32_t kRankMarks = 8, kRankDifference = 164, kRankGoals = 320, kRankPoints = 476;
    constexpr uint32_t kMarkColumn = 632, kDifference = 788, kGoals = 944, kPoints = 1100;
    constexpr uint32_t kPointsWeight = 59319, kDifferenceWeight = 1521, kGoalsWeight = 39;   // 39^3, 39^2, 39
    const SavedMacl savedMacl;
    const GuestFrame frame(1288);   // r8..r13, pr, MACL and 1256 bytes of columns
    for (uint32_t offset = 0;;) {
        store<uint32_t>(frame[kPoints] + offset, 0);
        store<uint32_t>(frame[kGoals] + offset, 0);
        store<uint32_t>(frame[kDifference] + offset, 0);
        store<uint32_t>(frame[kMarkColumn] + offset, 0);
        offset += 4;
        if (offset >= kColumnBytes) break;
        loop_back_edge(0x0C083DC2);
    }

    for (int32_t team = 0; team < team_count(record); ++team) {
        if (team != 0) loop_back_edge(0x0C083DEA);
        const uint32_t row = cell_row(record, team);
        const uint32_t slot = 4 * static_cast<uint32_t>(team);
        const uint32_t points = frame[kPoints] + slot;
        for (int32_t other = 0; other < team_count(record); ++other) {
            if (other != 0) loop_back_edge(0x0C083DFA);
            const uint32_t cell = row + kCellBytes * static_cast<uint32_t>(other);
            switch (load<int8_t>(cell + kResult)) {
                case kWin: store<uint32_t>(points, load<uint32_t>(points) + 1); [[fallthrough]];
                case kShootoutWin: store<uint32_t>(points, load<uint32_t>(points) + 1); [[fallthrough]];
                case kDraw:
                case kPkWin: store<uint32_t>(points, load<uint32_t>(points) + 1); break;
                default: break;
            }
            const uint32_t goals = frame[kGoals] + slot;
            store<uint32_t>(goals, load<uint32_t>(goals) + load<uint8_t>(cell));
            const uint32_t difference = frame[kDifference] + slot;
            store<uint32_t>(difference, load<uint32_t>(difference) +
                                            (static_cast<uint32_t>(load<uint8_t>(cell)) - load<uint8_t>(cell + 1)));
        }
        store<uint32_t>(frame[kMarkColumn] + slot, static_cast<uint32_t>(mark(record, team)));
    }

    auto rank = [&](uint32_t values, uint32_t ranks) {
        call_game(kRankDescending, values, ranks, static_cast<uint32_t>(team_count(record)));
    };
    rank(frame[kPoints], frame[kRankPoints]);
    rank(frame[kDifference], frame[kRankDifference]);
    rank(frame[kGoals], frame[kRankGoals]);
    rank(frame[kMarkColumn], frame[kRankMarks]);

    for (int32_t team = 0; team < team_count(record); ++team) {
        if (team != 0) loop_back_edge(0x0C083EF6);
        const uint32_t slot = 4 * static_cast<uint32_t>(team);
        const uint32_t teams = static_cast<uint32_t>(team_count(record));
        uint32_t score = multiply_32(teams - load<uint32_t>(frame[kRankPoints] + slot), kPointsWeight);
        score += multiply_32(teams - load<uint32_t>(frame[kRankDifference] + slot), kDifferenceWeight);
        score += multiply_32(teams - load<uint32_t>(frame[kRankGoals] + slot), kGoalsWeight);
        score += load<uint32_t>(frame[kRankMarks] + slot);
        store<uint32_t>(frame[kRankPoints] + slot, score);
    }
    rank(frame[kRankPoints], frame[kPoints]);

    // The teams by final rank: the first index holding rank 0, then rank 1, ...; both loops end once every team
    // is placed (the original sets both counters to the team count).
    int32_t placed = 0;
    for (int32_t position = 0; position < team_count(record); ++position) {
        if (position != 0) loop_back_edge(0x0C083F5A);
        for (int32_t team = 0; team < team_count(record); ++team) {
            if (team != 0) loop_back_edge(0x0C083F78);
            if (load<int32_t>(frame[kPoints] + 4 * static_cast<uint32_t>(team)) != position) continue;
            store<uint8_t>(record + kRanking + static_cast<uint32_t>(static_cast<int8_t>(placed)),
                           static_cast<uint8_t>(team));
            ++placed;
            if (static_cast<int8_t>(placed) >= team_count(record)) {
                position = team_count(record);
                team = team_count(record);
            }
        }
    }
}

// State 7, sub-state 0 (scene_bracket_counter_bump @0C098992) and state 8, sub-state 0 (scene_match_intro_counter_bump
// @0C0996E4): move on to sub-state 1.
int32_t session_next_substate(ContextPointer context) { return advance_substate(context, 1); }

// State 7, sub-state 1 (scene_bracket_reset_vars @0C09899C): points the slot screen at the slot record, clears its
// bytes +2..+6 and resets the match variables.
int32_t session_slots_reset(ContextPointer context) {
    {
        const GuestFrame frame(4);   // the saved return address
        store<uint32_t>(kSlotRecordPointer, kSlotRecord);
        clear_slot_bytes(kSlotRecord);
        call_game(kResetMatchVars, 0u);
    }
    return advance_substate(context, 1);
}

// State 7, sub-state 2 (scene_bracket_select_slot_jump @0C0989BE): once the slot record's first byte is 1 it is
// cleared and the scene moves on; until then match_select_slot(4) (a tail call). Only the handler table 0C134680
// reaches it, and its dispatcher ignores r0, so nothing is returned.
void session_slots_wait(ContextPointer context) {
    const uint32_t slots = load<uint32_t>(kSlotRecordPointer);
    if (load<int8_t>(slots) == 1) {
        store<uint8_t>(slots, 0);
        advance_substate(context, 1);
        return;
    }
    tail_call_game(kSelectSlot, 4u);
}

// State 8, sub-state 1 (scene_match_intro_release_tail @0C0996EE): resets the screen's layers, loads the session
// music (sound 484 on channel 11, track 32) and asset group 44, plays out the unattended pairings and ranks the
// table, clears the record's bytes +0, +13, +4 and +5; then match_select_slot(14) once every pairing is played,
// else the next sub-state; last match_reset_vars(0) (a tail call). MACL is saved and restored.
int32_t session_round_begin(ContextPointer context) {
    constexpr uint32_t kSessionSound = 484, kSessionChannel = 11, kSoundFlags = 4, kSessionTrack = 32;
    constexpr uint32_t kSessionAssets = 44, kSessionOverSlot = 14;
    {
        const GuestFrame frame(12);   // r13, pr and MACL
        const SavedMacl savedMacl;
        call_game(kClearLayerFlagsThunk);
        call_game(kResetLayers);
        call_game(kLoadSound, kSessionSound, kSessionChannel, kSoundFlags);
        call_game(kPlayTrack, kSessionTrack);
        call_game(kAssetSlotUpdate, kSessionAssets);
        clear_record_byte_4(session_record());
        simulate_unattended_pairings(session_record());
        rank_session_table(session_record());
        for (const uint32_t offset : {0u, 13u, 4u, 5u}) store<uint8_t>(session_record() + offset, 0);
        const int32_t played = load<int16_t>(session_record() + kPairIndex);
        if (played >= pairing_count())
            call_game(kSelectSlot, kSessionOverSlot);
        else
            advance_substate(context, 1);
    }
    return tail_call_game<int32_t>(kResetMatchVars, 0u);
}

// State 8, sub-state 2 (scene_match_setup_release @0C09977A): runs the match setup screen; when it is done
// releases asset group 44 and moves on. Returns 0 while the screen runs, else the new sub-state.
int32_t session_setup_screen(ContextPointer context) {
    constexpr uint32_t kSessionAssets = 44;
    const GuestFrame frame(4);   // the saved return address
    if (call_game<int32_t>(kMatchSetupScreen, session_record()) == 0) return 0;
    call_game(kReleaseGroup, kSessionAssets);
    return advance_substate(context, 1);
}

// State 8, sub-state 3 (scene_match_setup_cue @0C0997F8): cues the crowd (127), shows the stadium board line for the
// pairing's form - board 4 when its balance of wins over losses is negative, 3 up to 5, 2 up to 10, 1 up to 20,
// else 0 - and ends like every match setup (state bytes, slot 2, 45 frames).
void session_setup_board(ContextPointer context) {
    constexpr uint32_t kCrowdCue = 127;
    const GuestFrame frame(8);   // r13 and pr
    call_game(kCueCommand, kCrowdCue);
    const int32_t balance = static_cast<int16_t>(pairing_win_balance(session_record()));
    int32_t board;
    if (balance < 0)
        board = 4;
    else if (balance <= 5)
        board = 3;
    else if (balance <= 10)
        board = 2;
    else if (balance <= 20)
        board = 1;
    else
        board = 0;
    show_stadium_board(context, board, 0);
    finish_match_setup(context);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0837B8, hud_advance_pair_index, game::competition::clear_slot_bytes)
VS2_GAME_FUNCTION(0x0C07FB0C, team_select_clear_flag_4, game::competition::clear_record_byte_4)
VS2_GAME_FUNCTION(0x0C0844FA, hud_store_record_words_8_4, game::competition::pairing_win_balance)
VS2_GAME_FUNCTION(0x0C0834CE, hud_group_simulate_step, game::competition::simulate_unattended_pairings)
VS2_GAME_FUNCTION(0x0C083DA0, hud_rank_entries_descending, game::competition::rank_session_table)
VS2_GAME_FUNCTION(0x0C098992, scene_bracket_counter_bump, game::competition::session_next_substate)
VS2_GAME_FUNCTION(0x0C0996E4, scene_match_intro_counter_bump, game::competition::session_next_substate)
VS2_GAME_FUNCTION(0x0C09899C, scene_bracket_reset_vars, game::competition::session_slots_reset)
VS2_GAME_FUNCTION(0x0C0989BE, scene_bracket_select_slot_jump, game::competition::session_slots_wait)
VS2_GAME_FUNCTION(0x0C0996EE, scene_match_intro_release_tail, game::competition::session_round_begin)
VS2_GAME_FUNCTION(0x0C09977A, scene_match_setup_release, game::competition::session_setup_screen)
VS2_GAME_FUNCTION(0x0C0997F8, scene_match_setup_cue, game::competition::session_setup_board)
