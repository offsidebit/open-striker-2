// Random picks among the 32 numbered entries of a draw: the entry already chosen is kept apart and four other entries
// are drawn by shuffling the numbers 0..31 together with a table of "taken" flags.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kRandomNext = 0x0C027580;       // rand_next(): 15-bit value
constexpr uint32_t kRandomSeed = 0x0C0275C0;       // rand_seed(seed)

constexpr uint32_t kContextMatchState = 52;        // context word: record holding the seed
constexpr uint32_t kMatchStateSeed = 44;           // its word: the seed value
constexpr uint32_t kSourceChosen = 6065;           // signed byte of the source: the entry chosen beforehand

constexpr uint32_t kEntryCount = 32;
constexpr uint32_t kFrameBytes = 108;              // six saved registers, the return address and 80 bytes of locals
constexpr uint32_t kFlagsOffset = 16;              // frame: 32 flag bytes
constexpr uint32_t kNumbersOffset = 48;            // frame: the 32 numbers
constexpr uint32_t kSourceWord = 0, kNumbersEnd = 4, kFlagsStart = 8, kNumbersStart = 12;   // frame words
constexpr uint32_t kOutChosen = 1, kOutFirstPick = 2, kOutPickCount = 4, kOutLastCode = 6;
constexpr uint8_t kCodeIfChosen37 = 38, kCodeOtherwise = 37;   // byte stored last; 37 flips to 38 and back
constexpr int32_t kChosen37 = 37;

// A draw position in 0..31 from the random generator, as the original computes it for negative values too (the
// generator itself never returns one).
int32_t draw_position() {
    int32_t value = call_game<int32_t>(kRandomNext);
    if (value >= 0) {
        value &= 31;
    } else {
        value = -(-value & 31);
    }
    return static_cast<int8_t>(value);
}

uint32_t signed_byte(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
}

}  // namespace

// competition_pick_random_entries @0C085D6C(out, source): fills `out` with the entry chosen in `source` (+1), four other entries (+2..+5)
// and a code byte (+6) that is 38 when the chosen entry is 37 and 37 otherwise. The numbers 0..31 and a table of
// flags (all clear, the chosen entry's set) are shuffled with the same random swaps, so the flags stay with their
// numbers; the first four numbers whose flag is clear are then taken and their flags set. The loop counters live in
// the original's frame words and the swaps may reach them, so the frame is real memory here as well.
void pick_random_entries(uint32_t out, uint32_t source, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t flags = frame[kFlagsOffset];
    const uint32_t numbers = frame[kNumbersOffset];
    store<uint32_t>(frame[kSourceWord], source);
    for (uint32_t index = 0; index < kEntryCount; ++index) {
        store<uint8_t>(numbers + index, static_cast<uint8_t>(index));
        store<uint8_t>(flags + index, 0);
    }
    // The chosen entry's byte is re-read from the source each time, as the original does.
    const auto chosen_address = [&] { return load<uint32_t>(frame[kSourceWord]) + kSourceChosen; };
    store<uint8_t>(out + kOutChosen, static_cast<uint8_t>(load<int8_t>(chosen_address())));
    if (!(load<int8_t>(chosen_address()) >= static_cast<int32_t>(kEntryCount))) {
        store<uint8_t>(flags + signed_byte(chosen_address()), 1);
    }

    const uint32_t matchState = load<uint32_t>(context.address + kContextMatchState);
    call_game<void>(kRandomSeed, load<uint32_t>(matchState + kMatchStateSeed));
    uint32_t numberCursor = numbers, flagCursor = flags;
    store<uint32_t>(frame[kFlagsStart], flags);
    store<uint32_t>(frame[kNumbersStart], numbers);
    store<uint32_t>(frame[kNumbersEnd], numbers + kEntryCount);
    while (numberCursor < load<uint32_t>(frame[kNumbersEnd])) {
        const uint32_t position = static_cast<uint32_t>(draw_position());
        const uint32_t swapNumber = numbers + position, swapFlag = flags + position;
        const uint8_t heldNumber = load<uint8_t>(numberCursor);
        store<uint8_t>(numberCursor, load<uint8_t>(swapNumber));
        ++numberCursor;
        store<uint8_t>(swapNumber, heldNumber);
        const uint8_t otherFlag = load<uint8_t>(swapFlag);
        const uint8_t heldFlag = load<uint8_t>(flagCursor);
        store<uint8_t>(flagCursor, otherFlag);
        ++flagCursor;
        store<uint8_t>(swapFlag, heldFlag);
    }

    uint32_t outCursor = out + kOutFirstPick;
    uint32_t flagWriter = load<uint32_t>(frame[kFlagsStart]);
    uint32_t numberReader = load<uint32_t>(frame[kNumbersStart]);
    uint32_t index = 0;
    while (outCursor < out + kOutFirstPick + kOutPickCount) {
        const bool taken = load<int8_t>(flags + index) != 0;
        ++index;
        if (!taken) {
            store<uint8_t>(outCursor, static_cast<uint8_t>(load<int8_t>(numberReader)));
            ++outCursor;
            store<uint8_t>(flagWriter, 1);
        }
        ++numberReader;
        ++flagWriter;
    }
    const bool chosenIs37 = load<int8_t>(chosen_address()) == kChosen37;
    store<uint8_t>(out + kOutLastCode, chosenIs37 ? kCodeIfChosen37 : kCodeOtherwise);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C085D6C, competition_pick_random_entries, game::competition::pick_random_entries)