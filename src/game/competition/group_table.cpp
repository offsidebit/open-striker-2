// The lower panel of the group menu: one group's cross table. The group's four teams are the record's cells
// (two bytes each at +15: a mark, 112 = 'p' for the player's teams, and a team code) from `cellBase`; each team's
// schedule entry (13 bytes per team code at 0C25AC20) gives its position in the group (+12), which orders the rows
// and columns. A row shows the team's icon, its goal difference and points (its standing at +256: 8 bytes per cell,
// wins +0, draws +2, goals for +4 and against +6), and one box per opponent with the pairing's outcome sprite.
// Everything is placed in units from (8 * column, 8 * row); the shift arguments slide the panel.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawFramedBox = 0x0C08C0E2;    // hud_draw_framed_box(content, style, x, y, width, alpha)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawCellIcon = 0x0C08C1FC;     // hud_draw_cell_icon(column, row, kind, animated)
constexpr uint32_t kDrawIconStrip = 0x0C08C294;    // hud_draw_icon_strip(column, row, kind)
constexpr uint32_t kDrawSignedNumber = 0x0C08C3C4; // hud_draw_signed_number(value, x, y)
constexpr uint32_t kDrawCellNumber = 0x0C08C302;   // hud_draw_cell_number(column, row, value)
constexpr uint32_t kPairingOutcome = 0x0C089AD4;   // tournament_pairing_outcome(record, group, first, second)

constexpr uint32_t kCells = 15, kCellBytes = 2, kTeamCode = 1;
constexpr uint32_t kStandings = 256, kStandingBytes = 8;
constexpr uint32_t kWins = 0, kDraws = 2, kGoalsFor = 4, kGoalsAgainst = 6;
constexpr int32_t kPointsPerWin = 3;
constexpr uint32_t kSchedules = 0x0C25AC20, kScheduleBytes = 13, kGroupPosition = 12;
constexpr int8_t kMark = 112;   // 'p'
constexpr int32_t kTeams = 4;

// Outcome sprites by tournament_pairing_outcome's result (0 or anything else: not played yet, drawn larger).
constexpr uint32_t kOutcomeSprites[] = {18863, 18865, 18864, 18866};
constexpr float kOutcomeDx = 16.0f, kOutcomeDy = 8.0f, kPendingDx = 24.0f, kPendingDy = 16.0f;

// Sprites.
constexpr uint32_t kPointsHeader = 18779, kDifferenceHeader = 18783, kHeaderLabelA = 18957, kHeaderLabelB = 18960;
constexpr uint32_t kMarkedBox = 18796, kPlainBox = 18782, kMarkedOpponentBox = 18797, kOwnPairing = 18776;
constexpr uint32_t kNoContent = 0;
constexpr uint32_t kStyleHeader = 1, kStyleCell = 0;

// Layout, in units.
constexpr float kUnit = 8.0f;
constexpr float kHeaderY = 160.0f, kHeaderLabelY = 176.0f, kFirstRowY = 208.0f, kRowHeight = 48.0f;
constexpr float kColumnsX = 200.0f, kColumnWidth = 64.0f;
constexpr float kPointsX = 520.0f, kDifferenceX = 456.0f, kHeaderLabelAX = 528.0f, kTeamX = 56.0f;
constexpr float kSignedNumberX = 552.0f, kSignedNumberY = 216.0f;
constexpr float kBoxWidth = 8.0f, kTeamBoxWidth = 18.0f;
constexpr float kOne = 1.0f;
constexpr float kDimmed = 0x1.333332p-1f;          // 0.6 (0x3F199999)
constexpr float kLabelDepth = 0x1.02ddfcp-9f;      // 0.001975 (0x3B016EFE)
constexpr float kOutcomeDepth = 0x1.023638p-9f;    // 0.00197 (0x3B011B1C)
constexpr int32_t kStripColumn = 8, kNumberColumn = 3;

// Locals of the original frame: the positions it fills are read back from there (a position that no team has keeps
// what the stack held).
constexpr uint32_t kTeamByPosition = 100, kCodeByPosition = 104;
constexpr uint32_t kFrameBytes = 156;              // r8..r13, fr12..fr15, pr, MACL and 108 bytes of locals

// A unit position to its grid cell, as the original rounds it: truncated, then divided by 8 towards zero.
int32_t to_cell(float units) { return static_cast<int32_t>(op_ftrc(units)) / 8; }

uint32_t u(int32_t value) { return static_cast<uint32_t>(value); }

void draw_box(uint32_t content, uint32_t style, float x, float y, float width, float alpha) {
    call_game(kDrawFramedBox, content, style, x, y, width, alpha);
}

void draw_sprite(uint32_t asset, float x, float y, float depth) {
    call_game(kDrawSpriteAlpha, asset, x, y, kOne, kOne, depth, kOne);
}

// The team icon at a cell; the original pushes a zero word for it.
void draw_team_icon(int32_t column, int32_t row, int32_t team) {
    const PushedWords pushed{0};
    call_game(kDrawCellIcon, u(column), u(row), u(team), 0u);
}

}  // namespace

// group_table_draw @0C089B88(record, cellBase, column, row): draws the cross table of the group whose cells start at
// `cellBase` (group = cellBase / 4): a header of column boxes, the two figure headers and their labels, then a row
// per position. A row's boxes are full opacity for a marked team and dimmed (0.6) otherwise; the opponent boxes
// show the pairing outcome, the team's own column an empty box with sprite 18776.
void draw_group_table(uint32_t record, int32_t cellBase, int32_t column, int32_t row) {
    const SavedCalleeSavedFloats savedFloats;   // the original saves and restores fr12..fr15 and MACL
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const float left = static_cast<float>(column) * kUnit;
    const float top = static_cast<float>(row) * kUnit;

    // Order the four teams by their group position.
    const uint32_t cells = record + kCells + kCellBytes * u(cellBase);
    const int32_t codes[kTeams] = {load<int8_t>(cells + 1), load<int8_t>(cells + 3), load<int8_t>(cells + 5),
                                   load<int8_t>(cells + 7)};
    uint32_t schedules[kTeams];
    for (int32_t team = 0; team < kTeams; ++team) {
        schedules[team] = kSchedules + u(multiply_s16(kScheduleBytes, u(codes[team])));
        const uint32_t position = u(load<int8_t>(schedules[team] + kGroupPosition));
        store<int8_t>(frame[kCodeByPosition] + position, static_cast<int8_t>(codes[team]));
    }
    for (int32_t team = 0; team < kTeams; ++team) {
        const uint32_t position = u(load<int8_t>(schedules[team] + kGroupPosition));
        store<int8_t>(frame[kTeamByPosition] + position, static_cast<int8_t>(team));
    }
    const auto team_at = [&](int32_t position) { return load<int8_t>(frame[kTeamByPosition] + u(position)); };

    // The header.
    const float headerY = top + kHeaderY;
    const float pointsX = left + kPointsX, differenceX = left + kDifferenceX;
    draw_box(kPointsHeader, kStyleHeader, pointsX, headerY, kBoxWidth, kOne);
    draw_box(kDifferenceHeader, kStyleHeader, differenceX, headerY, kBoxWidth, kOne);
    const float labelY = top + kHeaderLabelY;
    draw_sprite(kHeaderLabelA, left + kHeaderLabelAX, labelY, kLabelDepth);
    draw_sprite(kHeaderLabelB, differenceX, labelY, kLabelDepth);

    const int32_t group = cellBase / 4;
    const float teamX = left + kTeamX;
    const int32_t headerIconRow = to_cell(headerY) + 1;
    const int32_t teamColumn = to_cell(teamX);
    const float signedNumberX = left + kSignedNumberX;
    const int32_t numberColumn = to_cell(differenceX) + kNumberColumn;

    for (int32_t position = 0; position < kTeams; ++position) {
        const uint32_t standing = record + kStandings + kStandingBytes * u(team_at(position) + cellBase);
        const int32_t difference = load<int16_t>(standing + kGoalsFor) - load<int16_t>(standing + kGoalsAgainst);
        const int32_t points = kPointsPerWin * load<int8_t>(standing + kWins) + load<int8_t>(standing + kDraws);
        const uint32_t cell = record + kCells + kCellBytes * u(team_at(position) + cellBase);
        const int32_t teamCode = load<int8_t>(cell + kTeamCode);
        const float slot = static_cast<float>(position);

        // The team's column box in the header and the boxes of its row.
        const bool marked = load<int8_t>(cell) == kMark;
        const uint32_t headerBox = marked ? kMarkedBox : kPlainBox;
        const uint32_t pointsBox = marked ? kPointsHeader : kPlainBox;
        const uint32_t differenceBox = marked ? kDifferenceHeader : kPlainBox;
        const float alpha = marked ? kOne : kDimmed;
        draw_box(headerBox, kStyleHeader, slot * kColumnWidth + left + kColumnsX, headerY, kBoxWidth, alpha);
        const float rowY = slot * kRowHeight + top + kFirstRowY;
        draw_box(pointsBox, kStyleCell, pointsX, rowY, kBoxWidth, alpha);
        draw_box(differenceBox, kStyleCell, differenceX, rowY, kBoxWidth, alpha);
        draw_box(headerBox, kStyleHeader, teamX, rowY, kTeamBoxWidth, alpha);

        // The team's icon above its column and at the start of its row, its strip, difference and points.
        draw_team_icon(to_cell(slot * kColumnWidth + left + kColumnsX) + 1, headerIconRow, teamCode);
        const float rowTop = slot * kRowHeight + top;
        const int32_t iconRow = to_cell(rowTop + kFirstRowY) + 1;
        draw_team_icon(teamColumn + 1, iconRow, teamCode);
        call_game(kDrawIconStrip, u(teamColumn + kStripColumn), u(iconRow), u(teamCode));
        call_game(kDrawSignedNumber, u(difference), signedNumberX, rowTop + kSignedNumberY);
        call_game(kDrawCellNumber, u(numberColumn), u(iconRow), u(points));

        // The row's boxes against each opponent.
        const float opponentRowTop = kRowHeight * slot + top;
        const float opponentRowY = opponentRowTop + kFirstRowY;
        for (int32_t opponent = 0; opponent < kTeams; ++opponent) {
            const float columnLeft = kColumnWidth * static_cast<float>(opponent) + left;
            if (opponent == position) {
                const float x = columnLeft + kColumnsX;
                draw_box(kNoContent, kStyleCell, x, opponentRowY, kBoxWidth, kOne);
                call_game(kDrawSpriteAlpha, kOwnPairing, x, opponentRowY, kOne, kOne, kOutcomeDepth, kOne);
                continue;
            }
            float dx = kOutcomeDx, dy = kOutcomeDy;
            const int8_t outcome = static_cast<int8_t>(
                call_game<uint32_t>(kPairingOutcome, record, u(group), u(team_at(position)), u(team_at(opponent))));
            uint32_t outcomeSprite;
            if (outcome >= 1 && outcome <= 3) {
                outcomeSprite = kOutcomeSprites[outcome];
            } else {
                outcomeSprite = kOutcomeSprites[0];
                dx = kPendingDx;
                dy = kPendingDy;
            }
            const uint32_t rowCell = record + kCells + kCellBytes * u(team_at(position) + cellBase);
            if (load<int8_t>(rowCell) == kMark) {
                draw_box(kMarkedOpponentBox, kStyleCell, columnLeft + kColumnsX, opponentRowY, kBoxWidth, kOne);
            } else {
                draw_box(kPlainBox, kStyleCell, columnLeft + kColumnsX, opponentRowY, kBoxWidth, kDimmed);
            }
            call_game(kDrawSpriteAlpha, outcomeSprite, (columnLeft + dx) + kColumnsX,
                      (opponentRowTop + dy) + kFirstRowY, kOne, kOne, kOutcomeDepth, kOne);
        }
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C089B88, group_table_draw, game::competition::draw_group_table)