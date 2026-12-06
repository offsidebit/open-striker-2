// Deciding a knockout match's winner for competition_store_match_winner (round_results.cpp) from the two scores or a
// side number; byte +5 of the record says the record's sides are swapped.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kStoreMatchWinner = 0x0C086BE2;   // competition_store_match_winner(record, result, _, fallback)
constexpr uint32_t kSidesSwapped = 5;                // s8

bool sides_swapped(uint32_t record) { return load<int8_t>(record + kSidesSwapped) != 0; }

}  // namespace

// competition_slot_pair_step_if_flag5: with the scores swapped when the record's sides are, nothing happens on a
// draw (the low bytes equal); otherwise the winner is stored - result 0 when the first score is higher, else 1 - as a
// tail call that passes the second score and its low byte as the third and fourth arguments, as the registers held
// them.
void store_winner_from_scores(uint32_t record, uint32_t first, uint32_t second) {
    if (sides_swapped(record)) {
        const uint32_t swapped = first;
        first = second;
        second = swapped;
    }
    const uint32_t a = first & 0xFF, b = second & 0xFF;
    if (a == b) return;
    const uint32_t result = static_cast<int32_t>(a) > static_cast<int32_t>(b) ? 0 : 1;
    tail_call_game(kStoreMatchWinner, record, result, second, b);
}

// competition_slot_pair_step_flag5_arg: stores the winner given the winning side (1 or another value, low byte),
// read the other way round when the record's sides are swapped; the side byte and the caller's fourth argument are
// passed on as the third and fourth arguments (a tail call).
void store_winner_from_side(uint32_t record, uint32_t side, uint32_t, uint32_t fallback) {
    const uint32_t sideByte = side & 0xFF;
    const bool sideOne = sideByte == 1;
    const uint32_t result = sides_swapped(record) ? (sideOne ? 1 : 0) : (sideOne ? 0 : 1);
    tail_call_game(kStoreMatchWinner, record, result, sideByte, fallback);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C087F78, competition_slot_pair_step_if_flag5, game::competition::store_winner_from_scores)
VS2_GAME_FUNCTION(0x0C087FA0, competition_slot_pair_step_flag5_arg, game::competition::store_winner_from_side)
