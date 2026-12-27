// The head-to-head table of the session (competition/records.h): headToHead has one row and one column per team. Cell
// (row, column) holds the row team's goals, the column team's goals and a result code. The pair of teams playing is the
// session's pairing at its pairing index; sidesSwapped set means the sides are the other way round. The team numbers
// and the index are not bounded, so the cells and pairs are reached by address.
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

using competition::MatchResult;
using competition::Pairing;
using competition::Session;
constexpr uint32_t kRowBytes = sizeof(Session::headToHead[0]), kCellBytes = sizeof(MatchResult);
constexpr uint32_t kGoalsFor = offsetof(MatchResult, goalsFor), kGoalsAgainst = offsetof(MatchResult, goalsAgainst);
constexpr uint32_t kResult = offsetof(MatchResult, outcome);

// Result codes.
constexpr uint8_t kWin = 1, kLoss = 2, kDraw = 3, kShootoutWin = 6, kShootoutLoss = 7;
constexpr uint8_t kPkWin = 4, kPkLoss = 5;
constexpr uint8_t kDecidedOnPenalties = 2;   // context +12 -> byte +9

uint32_t pair_address(uint32_t record) {
    const int16_t index = in_game_memory<Session>(record).pairingIndex;
    return record + offsetof(Session, pairings) + sizeof(Pairing) * static_cast<uint32_t>(static_cast<int32_t>(index));
}

}  // namespace

// hud_copy_record_bytes_pair (match_time_up_countdown): records the score `goalsA`:`goalsB` of the pair's first
// team A against B (swapped with the sides) in both cells and the result codes: a draw 3/3; otherwise win 1 / loss
// 2 for the higher score, or 6 / 7 when the match context's state byte (*(context + 12) + 9) is 2.  T is left as the original's last comparison.
void record_head_to_head_score(uint32_t record, uint32_t goalsA, uint32_t goalsB, ContextPointer context) {
    const uint32_t pair = pair_address(record);
    const uint32_t b = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair + 1)));
    const uint32_t a = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair)));
    if (in_game_memory<Session>(record).sidesSwapped != 0) {
        const uint32_t first = goalsA;
        goalsA = goalsB;
        goalsB = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(first)));
    }
    const uint32_t rowA = multiply_32(a, kRowBytes);
    const uint32_t rowB = multiply_32(b, kRowBytes);
    const uint32_t cellAB = record + offsetof(Session, headToHead) + rowA + kCellBytes * b;   // row A, column B
    const uint32_t cellBA = record + offsetof(Session, headToHead) + rowB + kCellBytes * a;
    store<uint8_t>(cellBA + kGoalsAgainst, static_cast<uint8_t>(goalsA));
    store<uint8_t>(cellAB + kGoalsFor, static_cast<uint8_t>(goalsA));
    store<uint8_t>(cellBA + kGoalsFor, static_cast<uint8_t>(goalsB));
    const uint32_t scoreA = goalsA & 0xFF, scoreB = goalsB & 0xFF;
    store<uint8_t>(cellAB + kGoalsAgainst, static_cast<uint8_t>(goalsB));
    if (scoreA == scoreB) {
        g_cpu.t = 1;
        store<uint8_t>(cellBA + kResult, kDraw);
        store<uint8_t>(cellAB + kResult, kDraw);
        return;
    }
    const bool penalties = load<uint8_t>(load<uint32_t>(context.address + 12) + 9) == kDecidedOnPenalties;
    g_cpu.t = penalties;
    if (static_cast<int32_t>(scoreA) > static_cast<int32_t>(scoreB)) {
        store<uint8_t>(cellAB + kResult, penalties ? kShootoutWin : kWin);
        store<uint8_t>(cellBA + kResult, penalties ? kShootoutLoss : kLoss);
    } else {
        store<uint8_t>(cellAB + kResult, penalties ? kShootoutLoss : kLoss);
        store<uint8_t>(cellBA + kResult, penalties ? kShootoutWin : kWin);
    }
}

// hud_copy_record_halfwords_pair (pk_shootout_report_result): sets the result codes of the pair's cells for
// `outcome` (low byte): 0 a draw (3 in both), 1 the first team won (4, the other 5), anything else the other way
// round. T is the original's last test (set for 0 and 1).
void record_head_to_head_outcome(uint32_t record, uint32_t outcome) {
    const uint32_t pair = pair_address(record);
    uint32_t b = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair + 1)));
    uint32_t a = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair)));
    if (in_game_memory<Session>(record).sidesSwapped != 0) {
        const uint32_t first = a;
        a = b;
        b = first;
    }
    const uint32_t code = outcome & 0xFF;
    const uint32_t rowA = multiply_32(a, kRowBytes);
    const uint32_t rowB = multiply_32(b, kRowBytes);
    const uint32_t cellAB = record + offsetof(Session, headToHead) + rowA + kCellBytes * b;
    const uint32_t cellBA = record + offsetof(Session, headToHead) + rowB + kCellBytes * a;
    if (code == 0) {
        g_cpu.t = 1;
        store<uint8_t>(cellBA + kResult, kDraw);
        store<uint8_t>(cellAB + kResult, kDraw);
    } else if (code == 1) {
        g_cpu.t = 1;
        store<uint8_t>(cellAB + kResult, kPkWin);
        store<uint8_t>(cellBA + kResult, kPkLoss);
    } else {
        g_cpu.t = 0;
        store<uint8_t>(cellAB + kResult, kPkLoss);
        store<uint8_t>(cellBA + kResult, kPkWin);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0835C6, hud_copy_record_bytes_pair, game::hud::record_head_to_head_score)
VS2_GAME_FUNCTION(0x0C083708, hud_copy_record_halfwords_pair, game::hud::record_head_to_head_outcome)
