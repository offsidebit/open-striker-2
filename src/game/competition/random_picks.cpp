// Random picks among the 32 numbered entries of a draw: the entry already chosen is kept apart and four other entries
// are drawn by shuffling the numbers 0..31 together with a table of "taken" flags.
#include <utility>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kContextMatchState = 52;        // context word: record holding the seed
constexpr uint32_t kMatchStateSeed = 44;           // its word: the seed value
constexpr uint32_t kSourceChosen = 6065;           // signed byte of the source: the entry chosen beforehand

constexpr uint32_t kEntryCount = 32;
constexpr uint32_t kOutChosen = 1, kOutFirstPick = 2, kOutPickCount = 4, kOutLastCode = 6;
constexpr uint8_t kCodeIfChosen37 = 38, kCodeOtherwise = 37;   // byte stored last; 37 flips to 38 and back
constexpr int32_t kChosen37 = 37;

// A draw position in 0..31 (the generator never returns a negative value).
int32_t draw_position() { return static_cast<int32_t>(call::rand_next() & (kEntryCount - 1)); }

}  // namespace

// competition_pick_random_entries @0C085D6C(out, source): fills `out` with the entry chosen in `source` (+1), four other entries (+2..+5)
// and a code byte (+6) that is 38 when the chosen entry is 37 and 37 otherwise. The numbers 0..31 and a table of
// flags (all clear, the chosen entry's set) are shuffled with the same random swaps, so the flags stay with their
// numbers; the first four numbers whose flag is clear are then taken and their flags set.
void pick_random_entries(uint32_t out, uint32_t source, ContextPointer context) {
    uint8_t numbers[kEntryCount];
    bool taken[kEntryCount] = {};
    for (uint32_t index = 0; index < kEntryCount; ++index) numbers[index] = static_cast<uint8_t>(index);
    const uint32_t chosenAddress = source + kSourceChosen;
    const int8_t chosen = load<int8_t>(chosenAddress);
    store<uint8_t>(out + kOutChosen, static_cast<uint8_t>(chosen));
    if (chosen >= 0 && chosen < static_cast<int32_t>(kEntryCount)) taken[chosen] = true;

    const uint32_t matchState = load<uint32_t>(context.address + kContextMatchState);
    call::rand_seed(load<uint32_t>(matchState + kMatchStateSeed));
    for (uint32_t index = 0; index < kEntryCount; ++index) {
        const int32_t position = draw_position();
        std::swap(numbers[index], numbers[position]);
        std::swap(taken[index], taken[position]);
    }

    uint32_t picked = 0;
    for (uint32_t index = 0; index < kEntryCount && picked < kOutPickCount; ++index) {
        if (!taken[index]) store<uint8_t>(out + kOutFirstPick + picked++, numbers[index]);
    }
    const bool chosenIs37 = load<int8_t>(chosenAddress) == kChosen37;
    store<uint8_t>(out + kOutLastCode, chosenIs37 ? kCodeIfChosen37 : kCodeOtherwise);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C085D6C, competition_pick_random_entries, game::competition::pick_random_entries)
