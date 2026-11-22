// The knockout bracket as the bracket screen shows it (one frame's worth of drawing).
//
// The record is the slot record of bracket_draw.cpp / bracket_screen.cpp: the match being played (+0) and the match
// shown (+1) as indexes into their round, the round being played (+3) and the round shown (+4), the screen step (+7),
// and the pair tables of the rounds - 4-byte entries of two 2-byte cells {mark, team code}, i.e. one run of cells per
// round: 16 first-round cells at +12, 8 at +44, 4 at +60, the final's 2 at +68 and the champion's cell at +72.
//
// Drawn, in this order:
//   * on the first screen step, while the played round is at most the final, the title of the round being played
//     (a sprite-layer entry; the opening round of an 8- or 4-team bracket uses the first round's title);
//   * every line of the bracket, plain (bracket_draw_path, rounds 0..3, 16 >> round cells each);
//   * lit, the path of every team that won its way up to the shown position: for each round already shown, a
//     first-round team whose code is in the next round's cell draws its path of that round, and the teams it beat
//     are marked out. Once the shown round is past 5 every path but the champion's is drawn at 0.4 opacity;
//   * one label per first-round cell (every second / fourth cell for 8 / 4 teams): the team's name, a three-piece
//     frame around it, a three-piece backing bar and a marker icon. The frame and the name show whether the team is
//     still in, out, or one of the two teams of the shown match - those pulse with the match state's counter; the
//     backing bar and the marker show whether the team's cell is attended (any mark but 'p'). When the knockout
//     record says the tournament is over, the champion is highlighted and everyone else drawn as out.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kReadShownPairs = 0x0C086B56;  // competition_read_slot_pairs_alt(record, first, second)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(type, layer, flags, asset)
constexpr uint32_t kDrawPath = 0x0C088FB8;          // bracket_draw_path(round, cell, lit, layout, opacity)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)

// The record.
constexpr uint32_t kPlayedRound = 3, kShownRound = 4, kShownMatch = 1, kStep = 7;
constexpr uint32_t kFirstRound = 12;                         // its 16 cells
constexpr uint32_t kRoundCells[] = {12, 44, 60, 68};         // the cells of rounds 0..2 and of the final
constexpr uint32_t kChampionTeam = 73;                       // the team code of the champion's cell (+72)
constexpr uint32_t kEntryBytes = 4, kCellBytes = 2, kMarkByte = 0, kTeamCode = 1;
constexpr int8_t kUnattended = 112;                          // 'p': the cell's team plays unattended
constexpr int8_t kFinalRound = 4;
constexpr int8_t kChampionDecided = 5;                       // past this shown round only the champion stays lit
constexpr int8_t kFirstStep = 0;

// The session record (its number of teams) and the knockout record of the current competition.
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSessionTeams = 1;                        // signed byte: 4, 8 or 16
constexpr uint32_t kKnockoutRecordPointer = 0x0C2DB094;
constexpr int8_t kFourTeams = 4, kEightTeams = 8;
constexpr uint32_t kLayoutSixteen = 0x0C192B60, kLayoutEight = 0x0C192B80, kLayoutFour = 0x0C192BA0;

// The match state's free-running word that bracket_draw also seeds its shuffle with; here it drives the pulse.
constexpr uint32_t kMatchState = 52, kStateCounter = 44;

// The round title: sprite_layer_alloc(3, 51, 4, title of the played round).
constexpr uint32_t kRoundTitles = 0x0C12E3EC;                // s16 asset per played round
constexpr int32_t kTitleType = 3, kTitleLayer = 51, kTitleFlags = 4;

// Bracket lines.
constexpr int32_t kAllCells = 16, kPathRounds = 4;
constexpr uint32_t kPlain = 0, kLit = 1;
constexpr float kOpaque = 1.0f;
constexpr float kDimmed = 0x1.999998p-2f;                    // 0.39999998 (0x3ECCCCCC), not 0.4f

// Labels: per number of teams the cell step and the row heights (s16, one per row of a half).
constexpr uint32_t kRowsSixteen = 0x0C12E2E0, kRowsEight = 0x0C12E2F0, kRowsFour = 0x0C12E2F8;
constexpr int32_t kStepSixteen = 1, kStepEight = 2, kStepFour = 4;
constexpr int32_t kCellsPerHalf = 8;
// Team name sprites (s16 per team code): out, still in, highlighted.
constexpr uint32_t kNamesOut = 0x0C12E2FC, kNamesIn = 0x0C12E34C, kNamesHighlighted = 0x0C12E39C;
// Three-piece bars (left cap, middle, right cap) per half, 6 assets per look.
constexpr uint32_t kFramePieces = 0x0C12E40C;                // by look (out 0, highlighted 1, in 2)
constexpr uint32_t kBackingPieces = 0x0C12E430;              // by attended (0 or 1)
constexpr int32_t kPiecesPerHalf = 3, kPiecesPerLook = 6;
constexpr int32_t kLookOut = 0, kLookHighlighted = 1, kLookIn = 2;
// Marker icons: 3 per attended value, by status (out 0, in 1, in the shown match 2).
constexpr uint32_t kMarkers = 0x0C12E448;
constexpr int32_t kMarkerOut = 0, kMarkerIn = 1, kMarkerShownMatch = 2;

// Label geometry, in 8-pixel columns from the half's origin (47 columns per half).
constexpr uint32_t kHalfColumns = 47;
constexpr int32_t kColumnPixels = 8;
constexpr int32_t kNameColumn = 8, kMarkerColumn = 6;
constexpr int32_t kLeftCapColumn = 4, kMiddleColumn = 7, kRightCapColumn = 26;
constexpr float kMiddleStretch = 19.0f;                      // the middle piece spans 19 columns
constexpr float kBarRise = -8.0f;                            // bars sit 8 pixels above the name and the marker
constexpr float kNameDepth = 0x1.042d88p-9f;                 // 0.0019849995 (0x3B0216C4)
constexpr float kFrameDepth = 0x1.0385c4p-9f;                // 0.0019799997 (0x3B01C2E2), also the marker's
constexpr float kBackingDepth = 0x1.04d55p-9f;               // 0.0019899998 (0x3B026AA8)
// The highlight pulse: |counter mod 60 - 30| / 50 + 0.4, a 60-frame triangle between 0.4 and 1.0.
constexpr int32_t kPulsePeriod = 60, kPulseHalf = 30;
constexpr float kPulseSpan = 50.0f;

// The original's frame: r8..r13, fr12..fr15, pr, macl and 144 bytes of locals. Its locals at +76 and +72 receive the
// two cells of the shown match; the 16-word table at +80 says per first-round cell whether its team is still in.
constexpr uint32_t kFrameBytes = 192;
constexpr uint32_t kShownFirstCell = 76, kShownSecondCell = 72;
constexpr uint32_t kStillIn = 80;

// Loop heads of the original (their back-edges are safe points).
constexpr uint32_t kPlainRowLoop = 0x0C086E72, kPlainCellLoop = 0x0C086E7E, kStillInFillLoop = 0x0C086EA4;
constexpr uint32_t kWinnerLoops[kPathRounds] = {0x0C086EDA, 0x0C086FF6, 0x0C08716E, 0x0C08729A};
constexpr uint32_t kRivalLoops[kPathRounds] = {0, 0, 0x0C0871EC, 0x0C0872EC};   // unrolled for groups of 2 and 4
constexpr uint32_t kLabelLoop = 0x0C0873A8;

int8_t s8(uint32_t address) { return load<int8_t>(address); }

int8_t session_teams() { return s8(load<uint32_t>(kSessionRecordPointer) + kSessionTeams); }

// Cell `cell` of the run of cells at `cells`. The original addresses entry cell / 2, half cell % 2 - the same place.
uint32_t cell_at(uint32_t record, uint32_t cells, int32_t cell) {
    return record + cells + kEntryBytes * static_cast<uint32_t>(cell / 2) +
           kCellBytes * static_cast<uint32_t>(cell % 2);
}

int8_t team_at(uint32_t record, uint32_t cells, int32_t cell) { return s8(cell_at(record, cells, cell) + kTeamCode); }

uint32_t still_in(uint32_t frameBase, int32_t cell) { return frameBase + kStillIn + 4 * static_cast<uint32_t>(cell); }

float to_float(uint32_t value) { return static_cast<float>(static_cast<int32_t>(value)); }

void draw_path(int32_t round, int32_t cell, uint32_t lit, uint32_t layout, float opacity) {
    call_game(kDrawPath, round, cell, lit, layout, opacity);
}

void draw_sprite(int16_t asset, float x, float y, float scaleX, float depth, float alpha) {
    call_game(kDrawSpriteAlpha, static_cast<int32_t>(asset), x, y, scaleX, kOpaque, depth, alpha);
}

// A bar of three pieces (assets `pieces[0..2]`): left cap, a middle stretched over 19 columns, right cap.
void draw_bar(uint32_t pieces, uint32_t halfColumn, float y, float depth, float alpha) {
    const auto x = [halfColumn](int32_t column) {
        return to_float((halfColumn + static_cast<uint32_t>(column)) * kColumnPixels);
    };
    draw_sprite(load<int16_t>(pieces), x(kLeftCapColumn), y, kOpaque, depth, alpha);
    draw_sprite(load<int16_t>(pieces + 2), x(kMiddleColumn), y, kMiddleStretch, depth, alpha);
    draw_sprite(load<int16_t>(pieces + 4), x(kRightCapColumn), y, kOpaque, depth, alpha);
}

// How many first-round cells the lit pass of `round` looks at: those of the matches already shown while that round
// is being shown (2, 4 or 8 cells per match), all 16 once it is behind.
int32_t cells_shown(uint32_t record, int8_t round) {
    if (s8(record + kShownRound) != round) return kAllCells;
    return static_cast<int32_t>(static_cast<uint32_t>(s8(record + kShownMatch)) << (round + 1));
}

// A path is dimmed once the champion is decided, unless it is the champion's.
float path_opacity(uint32_t record, int32_t cell) {
    if (s8(record + kShownRound) > kChampionDecided && team_at(record, kFirstRound, cell) != s8(record + kChampionTeam))
        return kDimmed;
    return kOpaque;
}

// The first-round team of `cell` won its match of `round`: the teams of the other cells of its group (2 cells for
// round 0, 4 for round 1, 8 for rounds 2 and 3 - the champion's pass repeats the final's group) are out.
void mark_rivals_out(uint32_t frameBase, int32_t cell, int32_t round) {
    const int32_t group = round < 2 ? 2 << round : kCellsPerHalf;
    const int32_t first = group * (round == 0 ? cell / group : game_div(cell, group));
    for (int32_t k = 1; k < group; ++k) {
        if (k > 1 && kRivalLoops[round] != 0) loop_back_edge(kRivalLoops[round]);
        store<uint32_t>(still_in(frameBase, first + (cell + k) % group), 0);
    }
}

// The lit pass of `round`: every first-round cell among the first `cells` whose team holds the next round's cell
// (the champion's cell after the final) draws its path of `round`.
void draw_winner_paths(uint32_t record, uint32_t frameBase, int32_t round, int32_t cells, uint32_t layout) {
    for (int32_t cell = 0; cell < cells; ++cell) {
        if (cell > 0) loop_back_edge(kWinnerLoops[round]);
        const int8_t winner = round + 1 < kPathRounds ? team_at(record, kRoundCells[round + 1], cell >> (round + 1))
                                                      : s8(record + kChampionTeam);
        if (winner != team_at(record, kFirstRound, cell)) continue;
        mark_rivals_out(frameBase, cell, round);
        draw_path(round, cell >> round, kLit, layout, path_opacity(record, cell));
    }
}

}  // namespace

// bracket_screen_draw @0C086DBC(record): draws the knockout bracket at the record's shown position - see the top of
// this file. The leftovers of its last sprite call stay in the scratch registers: bracket_screen_step reads them.
void draw_bracket_screen(uint32_t record, ContextPointer context) {
    const SavedMacl savedMacl;
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    const uint32_t frameBase = frame[0];

    const int8_t teams = session_teams();
    const uint32_t layout = teams == kFourTeams ? kLayoutFour : teams == kEightTeams ? kLayoutEight : kLayoutSixteen;
    call_game(kReadShownPairs, record, frame[kShownFirstCell], frame[kShownSecondCell]);

    if (s8(record + kStep) == kFirstStep && s8(record + kPlayedRound) <= kFinalRound) {
        const int8_t teamsNow = session_teams();
        const int8_t played = s8(record + kPlayedRound);
        const bool opening = (teamsNow == kFourTeams && played == 2) || (teamsNow == kEightTeams && played == 1);
        const int16_t title = load<int16_t>(kRoundTitles + (opening ? 0 : 2 * static_cast<uint32_t>(played)));
        call_game(kSpriteLayerAlloc, kTitleType, kTitleLayer, kTitleFlags, static_cast<int32_t>(title));
    }

    for (int32_t round = 0; round < kPathRounds; ++round) {
        if (round > 0) loop_back_edge(kPlainRowLoop);
        const int32_t cells = kAllCells >> round;
        for (int32_t cell = 0; cell < cells; ++cell) {
            if (cell > 0) loop_back_edge(kPlainCellLoop);
            draw_path(round, cell, kPlain, layout, kOpaque);
        }
    }

    // The still-in table lives in the original's frame and stays there: a shown match index out of range makes the
    // original write past it, and so does this.
    for (int32_t cell = 0; cell < kAllCells; ++cell) {
        if (cell > 0) loop_back_edge(kStillInFillLoop);
        store<uint32_t>(still_in(frameBase, cell), 1);
    }
    if (session_teams() > kEightTeams) draw_winner_paths(record, frameBase, 0, cells_shown(record, 0), layout);
    if (session_teams() > kFourTeams && s8(record + kShownRound) >= 1)
        draw_winner_paths(record, frameBase, 1, cells_shown(record, 1), layout);
    if (s8(record + kShownRound) >= 2) draw_winner_paths(record, frameBase, 2, cells_shown(record, 2), layout);
    // The champion's pass counts its cells as the final's pass does (round 2): it only runs past the final, where
    // that is always all 16.
    if (s8(record + kShownRound) > kFinalRound) draw_winner_paths(record, frameBase, 3, cells_shown(record, 2), layout);

    const int8_t labelTeams = session_teams();
    const int32_t step = labelTeams == kFourTeams ? kStepFour : labelTeams == kEightTeams ? kStepEight : kStepSixteen;
    const uint32_t rows = labelTeams == kFourTeams ? kRowsFour : labelTeams == kEightTeams ? kRowsEight : kRowsSixteen;
    const int8_t shownFirst = s8(frame[kShownFirstCell] + kTeamCode);
    const int8_t shownSecond = s8(frame[kShownSecondCell] + kTeamCode);
    for (int32_t cell = 0; cell < kAllCells; cell += step) {
        if (cell > 0) loop_back_edge(kLabelLoop);
        const bool in = load<uint32_t>(still_in(frameBase, cell)) != 0;
        uint32_t names = in ? kNamesIn : kNamesOut;
        int32_t look = in ? kLookIn : kLookOut;
        int32_t marker = in ? kMarkerIn : kMarkerOut;
        const uint32_t teamCell = cell_at(record, kFirstRound, cell);
        const int32_t attended = s8(teamCell + kMarkByte) != kUnattended ? 1 : 0;
        const int8_t team = s8(teamCell + kTeamCode);
        if (team == shownFirst || team == shownSecond) {
            names = kNamesHighlighted;
            look = kLookHighlighted;
            marker = kMarkerShownMatch;
        }
        // The tournament is over: the champion is highlighted, everyone else drawn as out (the marker keeps its
        // status, as in the original).
        const uint32_t knockout = load<uint32_t>(kKnockoutRecordPointer);
        if (s8(knockout + kShownRound) > kFinalRound) {
            const bool champion = s8(knockout + kChampionTeam) == s8(teamCell + kTeamCode);
            look = champion ? kLookHighlighted : kLookOut;
            names = champion ? kNamesHighlighted : kNamesOut;
        }

        const int32_t half = game_div(cell, kCellsPerHalf);
        const int32_t row = game_div(cell % kCellsPerHalf, step);
        const float y = static_cast<float>(load<int16_t>(rows + 2 * static_cast<uint32_t>(row)));
        float alpha = kOpaque;
        if (look == kLookHighlighted) {
            const uint32_t counter = load<uint32_t>(load<uint32_t>(context.address + kMatchState) + kStateCounter);
            const int32_t phase = game_mod(static_cast<int32_t>(counter), kPulsePeriod) - kPulseHalf;
            alpha = std::fabs(static_cast<float>(phase)) / kPulseSpan + kDimmed;
        }
        const uint32_t halfColumn = multiply_32(kHalfColumns, static_cast<uint32_t>(half));
        const auto x = [halfColumn](int32_t column) {
            return to_float((halfColumn + static_cast<uint32_t>(column)) * kColumnPixels);
        };
        const float barY = y + kBarRise;
        const uint32_t halfPieces = kPiecesPerHalf * static_cast<uint32_t>(half);

        const uint32_t name = names + 2 * static_cast<uint32_t>(s8(teamCell + kTeamCode));
        draw_sprite(load<int16_t>(name), x(kNameColumn), y, kOpaque, kNameDepth, kOpaque);
        draw_bar(kFramePieces + 2 * (halfPieces + kPiecesPerLook * static_cast<uint32_t>(look)), halfColumn, barY,
                 kFrameDepth, alpha);
        draw_bar(kBackingPieces + 2 * (halfPieces + kPiecesPerLook * static_cast<uint32_t>(attended)), halfColumn, barY,
                 kBackingDepth, kOpaque);
        const uint32_t icon = kMarkers + 2 * static_cast<uint32_t>(kPiecesPerHalf * attended + marker);
        draw_sprite(load<int16_t>(icon), x(kMarkerColumn), y, kOpaque, kFrameDepth, kOpaque);
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C086DBC, bracket_screen_draw, game::competition::draw_bracket_screen)
