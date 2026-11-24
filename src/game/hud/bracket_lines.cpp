// The lines of the tournament bracket, revealed round by round. The bracket has sixteen entries, eight on each half
// of the screen (the halves mirror each other horizontally, sharing the rows). Each match's winner (a 0/1 byte of the
// bracket record: +198..+205 for the eight first-round matches, +206..+209 for the four second-round ones, +210/+211
// for the two third-round ones) decides which of the pair's two rows the line starts from and whether it runs up or
// down towards the partner's row. The match record's byte +0x0B is the round being revealed: its lines grow with the
// reveal counter (300 minus the frames given), earlier rounds are drawn complete, and so is the revealed round once its
// number is in the bracket record's byte +160 (hud_meter_select_step copies it there when a button skips the reveal).
#include <cstdint>
#include <utility>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "player/zones/planar.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawLine = 0x0C08E87A;  // 0C08E87A(x0, y0, x1, y1): one line of the bracket

// Float tables. "half" is 0 for the left half, 1 for the right one; "winner" is a match's 0/1 winner byte.
constexpr uint32_t kTowardCentre = 0x0C17B2C0;  // by half: +1 / -1, the x direction towards the screen centre
constexpr uint32_t kTowardPartner = 0x0C17B2C8;  // by winner: -1 / +1, the y direction towards the pair's other row
constexpr uint32_t kRound1StartX = 0x0C17B2D0;  // by half: x where the entry lines start
constexpr uint32_t kRound1JoinX = 0x0C17B2D8;  // by half: x of the vertical joins of the first round
constexpr uint32_t kRound1Rows = 0x0C17B2E0;  // by 2 * pair + winner: eight rows, shared by both halves
constexpr uint32_t kRound2X = 0x0C17B300;  // by half: x of the vertical joins of the second round
constexpr uint32_t kRound2Rows = 0x0C17B308;  // by 2 * pair + winner; by pair: where a first-round pair joins
constexpr uint32_t kRound3X = 0x0C17B318;  // by half: x of the vertical joins of the third round
constexpr uint32_t kRound3Rows = 0x0C17B320;  // by pair: rows where second-round pairs join

// Bytes of the bracket record.
constexpr uint32_t kCompletedRound = 160;  // u8: the round whose reveal was skipped
constexpr uint32_t kRound1Winners = 198;  // s8[8]
constexpr uint32_t kRound2Winners = 206;  // s8[4]
constexpr uint32_t kRound3Winners = 210;  // s8[2]

constexpr uint32_t kMatchRecord = 0x0C;  // match controller: pointer to the match record
constexpr uint32_t kRevealedRound = 0x0B;  // match record: u8, the round being revealed (1..3)

constexpr int32_t kRevealFrames = 300;

// The pieces of each round's line and their full lengths.
constexpr float kRound1Run = 19.0f, kRound1Rise = 21.0f, kRound1Join = 25.0f;  // full: 65
constexpr float kRound1Full = 65.0f;
constexpr float kRound2Rise = 40.0f, kRound2Run = 24.0f;  // full: 64
constexpr float kRound2Full = 64.0f;
constexpr float kRound3Full = 97.0f;

float table_entry(uint32_t table, int32_t index) { return load<float>(table + 4 * static_cast<uint32_t>(index)); }

void draw_line(float x0, float y0, float x1, float y1) { call_game(kDrawLine, x0, y0, x1, y1); }

uint8_t completed_round(uint32_t bracket) { return load<uint8_t>(bracket + kCompletedRound); }

// Third round: one vertical line per half, from the winner's row towards the centre row.
void draw_round3(uint32_t bracket, float reveal) {
    for (int32_t half = 0; half < 2; ++half) {
        const int32_t winner = load<int8_t>(bracket + kRound3Winners + static_cast<uint32_t>(half));
        const float row = table_entry(kRound3Rows, winner);
        const float direction = table_entry(kTowardPartner, winner);
        const float x = table_entry(kRound3X, half);
        float length = completed_round(bracket) == 3 ? kRound3Full : reveal;
        if (length > kRound3Full) length = kRound3Full;
        draw_line(x, row, x, row + direction * length);
    }
}

// Second round: a vertical line from the winner's row, then a horizontal one towards the centre on the pair's row.
void draw_round2(uint32_t bracket, uint8_t round, float reveal) {
    for (int32_t match = 0; match < 4; ++match) {
        const int32_t half = match / 2, pair = match % 2;
        const int32_t winner = load<int8_t>(bracket + kRound2Winners + static_cast<uint32_t>(match));
        const float x = table_entry(kRound2X, half);
        const float row = table_entry(kRound2Rows, 2 * pair + winner);
        const float joinRow = table_entry(kRound3Rows, pair);
        const float towardCentre = table_entry(kTowardCentre, half);
        const float direction = table_entry(kTowardPartner, winner);
        const float length = (round > 2 || completed_round(bracket) == 2) ? kRound2Full : reveal;
        if (length > kRound2Rise) {
            draw_line(x, row, x, row + direction * kRound2Rise);
            const float rest = length - kRound2Rise;
            const float run = rest > kRound2Run ? towardCentre * kRound2Run : towardCentre * rest;
            draw_line(x, joinRow, x + run, joinRow);
        } else {
            draw_line(x, row, x, row + direction * length);
        }
    }
}

// First round: a horizontal line from the entry's row, a vertical one towards the partner's row, then a horizontal
// one towards the centre on the pair's join row.
void draw_round1(uint32_t bracket, uint8_t round, float reveal) {
    for (int32_t match = 0; match < 8; ++match) {
        const int32_t half = game_div(match, 4);
        const int32_t pair = match % 4;
        const int32_t winner = load<int8_t>(bracket + kRound1Winners + static_cast<uint32_t>(match));
        const float startX = table_entry(kRound1StartX, half);
        const float row = table_entry(kRound1Rows, 2 * pair + winner);
        const float towardCentre = table_entry(kTowardCentre, half);
        const float direction = table_entry(kTowardPartner, winner);
        float length = (round > 1 || completed_round(bracket) == 1) ? kRound1Full : reveal;
        if (!(length > kRound1Run)) {
            draw_line(startX, row, startX + towardCentre * length, row);
            continue;
        }
        draw_line(startX, row, startX + towardCentre * kRound1Run, row);
        length = length - kRound1Run;
        const float joinX = table_entry(kRound1JoinX, half);
        if (!(length > kRound1Rise)) {
            draw_line(joinX, row, joinX, row + direction * length);
            continue;
        }
        draw_line(joinX, row, joinX, row + direction * kRound1Rise);
        length = length - kRound1Rise;
        const float joinRow = table_entry(kRound2Rows, pair);
        const float run = length > kRound1Join ? towardCentre * kRound1Join : towardCentre * length;
        draw_line(joinX, joinRow, joinX + run, joinRow);
    }
}

}  // namespace

// hud_draw_bracket_line @0C08E87A: one bracket line from screen point (x0, y0) to (x1, y1) (640 x 480), drawn as
// model 29047 - a bar along x - on a matrix built from the identity: moved to the line's midpoint (screen centre at
// 320, 240, at the focal distance, everything in units of 100 pixels), turned about z to the line's direction
// (the match context's direction routine) and stretched to the line's length (0.022 high, 0.01 deep). The draw
// scale is the length, at least 2.2. The original orders the two x when either pair is out of order - its second
// test swaps the x again instead of the y, kept here - and leaves through a tail jump into the model drawer.
void draw_bracket_line(float x0, float y0, float x1, float y1, ContextPointer context) {
    constexpr uint32_t kFocal = 0x0C1147B6;  // camera_get_focal() -> float
    constexpr uint32_t kSetDrawScale = 0x0C02B420;  // gfx_set_ctx_1(scale)
    constexpr uint32_t kDrawModel = 0x0C1145A6;  // model_draw_index_unit(id): with the current matrix
    constexpr uint32_t kBarModel = 29047;
    constexpr float kHalf = 2.0f;  // fldi1 + fadd
    constexpr float kPixelsPerUnit = 100.0f;
    constexpr float kCentreX = -320.0f, kCentreY = -240.0f;  // added
    constexpr float kBarHeight = 0x1.6872aep-6f;  // 0.021999998 (0x3CB43957)
    constexpr float kBarDepth = 0x1.47ae14p-7f;  // 0.01 (0x3C23D70A)
    constexpr float kMinimumScale = 0x1.199998p+1f;  // 2.1999998 (0x400CCCCC)
    gfx::vector_unit::require_single_moves("hud_draw_bracket_line");
    {
        GuestFrame frame(36);  // fr12..fr15, pr and 16 bytes of locals
        float a = x0, b = x1;
        if (a > b) std::swap(a, b);
        if (y0 > y1) std::swap(a, b);
        const float midX = (a + b) / kHalf;
        const float midY = (y0 + y1) / kHalf;
        const float length = player::planar_distance(a - b, y0 - y1);
        const int16_t angle = static_cast<int16_t>(context_angle(context, y1 - y0, b - a));

        gfx::vector_unit::load_identity();
        const float focal = call_game<float>(kFocal);
        gfx::vector_unit::translate((midX + kCentreX) / kPixelsPerUnit, (midY + kCentreY) / kPixelsPerUnit,
                                    -focal / kPixelsPerUnit);
        const math::SineCosine turn = math::fsca_sin_cos(static_cast<uint16_t>(angle));
        gfx::vector_unit::rotate_z(turn.sin, turn.cos);
        gfx::vector_unit::scale_columns(length / kPixelsPerUnit, kBarHeight, kBarDepth);
        call_game(kSetDrawScale, length > kMinimumScale ? length : kMinimumScale);
    }
    tail_call_game(kDrawModel, kBarModel);
}

// hud_draw_tournament_bracket @0C108FE2: the round byte selects the entry point of a cascade - round 3 draws the
// third, second and first rounds, round 2 the second and first, round 1 the first; any other value draws nothing.
// The completed-round byte is re-read for every match (each line is drawn by game code in between). The original
// saves and restores fr12..fr15 around its own use of them.
void draw_tournament_bracket(uint32_t bracket, uint32_t frames, ContextPointer context) {
    SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(92);  // six registers, fr12..fr15, pr and 48 bytes of locals
    const uint8_t round = load<uint8_t>(load<uint32_t>(context.address + kMatchRecord) + kRevealedRound);
    const float reveal = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(kRevealFrames) - frames));
    switch (round) {
        case 3: draw_round3(bracket, reveal); [[fallthrough]];
        case 2: draw_round2(bracket, round, reveal); [[fallthrough]];
        case 1: draw_round1(bracket, round, reveal); break;
        default: break;
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C108FE2, hud_draw_tournament_bracket, game::hud::draw_tournament_bracket)
VS2_GAME_FUNCTION(0x0C08E87A, hud_draw_bracket_line, game::hud::draw_bracket_line)
