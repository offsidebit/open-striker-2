// Match set-up from the two cells (a mark byte and a team code byte) that name the teams of a match: the variant
// with a random draw. It decides whether the cells are exchanged (written to a flag the caller passes), gives each
// side its per-side words from its team code - the special codes 38 and 39 draw a random team - and rolls the two
// random words of the slots whose code byte is 37.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kRandSeed = 0x0C0275C0;          // rand_seed(seed)
constexpr uint32_t kRandNext = 0x0C027580;          // rand_next(): r0
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;      // rand_float_abs(): fr0
constexpr uint32_t kSetSlotValue = 0x0C0AC1FC;      // match_set_slot_value(slot, value)
constexpr uint32_t kSlotTransition = 0x0C085A8C;    // match_slot_transition_apply(slot, value)

constexpr uint32_t kModeRecordPointer = 0x0C2DA628; // word: mode record; byte +2
constexpr uint32_t kSpecialCodePointer = 0x0C2E48E0;
constexpr uint32_t kSpecialCodeBase = 30;           // byte per slot: 38 marks a slot with a drawn team
constexpr uint32_t kSwitchWord = 0x0C2855CC;        // word: 1 once a side has code 39
constexpr uint32_t kRandomWordA = 0x0C2C023C;       // words: 0 or 1, drawn when the record's +44 / +80 code is 37
constexpr uint32_t kRandomWordB = 0x0C2C0240;

// Match context.
constexpr uint32_t kContextMatchRecord = 12;        // word: match record
constexpr uint32_t kContextClock = 52;              // word: clock record
constexpr uint32_t kClockSeed = 44;                 // word: random seed
constexpr uint32_t kClockState = 8;                 // s16: 7 decides the exchange like mode byte +2 = 1

// Fields of the match record.
constexpr uint32_t kRecordUnmarkedBothOrNone = 8;   // byte: 1 when neither cell is marked
constexpr uint32_t kRecordDrawnTeam = 34;           // byte: the drawn team code
constexpr uint32_t kRecordFlag = 35;                // byte: 255, then the slot with a drawn team
constexpr uint32_t kRecordCodeA = 44;               // s8: 37 draws random word A
constexpr uint32_t kRecordFirstUnmarked = 60;       // byte
constexpr uint32_t kRecordFirstWord = 64;           // word
constexpr uint32_t kRecordCodeB = 80;               // s8: 37 draws random word B
constexpr uint32_t kRecordSecondUnmarked = 96;      // byte
constexpr uint32_t kRecordSecondWord = 100;         // word

constexpr uint32_t kCellMark = 0, kCellTeam = 1;
constexpr int8_t kMarkPlayer = 112;                 // 'p'
constexpr int8_t kCodeFull = 38, kCodeHalf = 39, kCodeThree = 3, kCodeRandomWord = 37;
constexpr uint32_t kFullValue = 264, kHalfValue = 72, kThreeValue = 8;
constexpr uint8_t kSpecialMarker = 38;
constexpr int32_t kModeSideOne = 1;
constexpr int8_t kModeRecordExchange = 1;
constexpr int16_t kClockExchange = 7;
constexpr int32_t kDrawSpan = 36, kTeamCount = 37;  // drawn team = (other cell's code + rand % 36) % 37
constexpr float kRandomWordScale = 2.0f;

// Six registers, fr15, pr and 8 bytes (the swap flag pointer and the mode byte).
constexpr uint32_t kFrameBytes = 40;

int32_t team_code(uint32_t cell) { return load<int8_t>(cell + kCellTeam); }
bool marked(uint32_t cell) { return load<int8_t>(cell + kCellMark) == kMarkPlayer; }
uint32_t signed_byte(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

// The draw of a special code: the drawn team depends on the *other* cell's team code (as the original reads it).
// The record address and that code stay pushed across the random call.
void draw_team(uint32_t matchRecord, uint32_t otherCell) {
    const uint32_t target = load<uint32_t>(matchRecord) + kRecordDrawnTeam;
    const int32_t otherCode = team_code(otherCell);
    const PushedWords pushed{target, static_cast<uint32_t>(otherCode)};
    const int32_t roll = call_game<int32_t>(kRandNext);
    const int32_t drawn = game_mod(static_cast<int32_t>(static_cast<uint32_t>(otherCode) +
                                                        static_cast<uint32_t>(game_mod(roll, kDrawSpan))),
                                   kTeamCount);
    store<uint8_t>(target, static_cast<uint8_t>(drawn));
}

// One side: the per-side words of the match record from its team code (38 and 39 also draw a team, 3 raises the
// side's own word to 8), then the slot value.
void set_up_side(uint32_t matchRecord, uint32_t slot, uint32_t cell, uint32_t otherCell, uint32_t ownWord) {
    const auto record = [&] { return load<uint32_t>(matchRecord); };
    const int8_t code = static_cast<int8_t>(team_code(cell));
    if (code == kCodeFull || code == kCodeHalf) {
        const uint32_t value = code == kCodeFull ? kFullValue : kHalfValue;
        if (code == kCodeHalf) store<uint32_t>(kSwitchWord, 1);
        store<uint32_t>(record() + kRecordFirstWord, value);
        store<uint32_t>(record() + kRecordSecondWord, value);
        store<uint8_t>(load<uint32_t>(kSpecialCodePointer) + kSpecialCodeBase + slot, kSpecialMarker);
        store<uint8_t>(record() + kRecordFlag, static_cast<uint8_t>(slot));
        draw_team(matchRecord, otherCell);
        call_game<void>(kSetSlotValue, slot, signed_byte(record() + kRecordDrawnTeam));
    } else {
        if (team_code(cell) == kCodeThree) store<uint32_t>(record() + ownWord, kThreeValue);
        call_game<void>(kSetSlotValue, slot, static_cast<uint32_t>(team_code(cell)));
    }
}

// A random word: rand_float_abs() * 2 truncated, the word's address pushed across the call.
void draw_random_word(uint32_t address) {
    const PushedWords pushed{address};
    const float roll = call_game<float>(kRandFloatAbs);
    store<uint32_t>(address, op_ftrc(roll * kRandomWordScale));
}

}  // namespace

// match_set_up_sides @0C0855FA(firstCell, secondCell, swapFlag, mode): clears the byte at `swapFlag`, seeds the
// random generator from the clock record and decides the exchange of the cells:
//  * both cells marked ('p'): no exchange;
//  * neither marked: the match record's byte +8 becomes 1 and the cells are exchanged when the first mark is greater;
//  * one marked: byte +8 becomes 0 and the cells are exchanged when the tested cell is the marked one - the second
//    cell when `mode` is 1 and the mode record has 1 at +2 or the clock record has 7 at +8, otherwise the first.
// The flag byte (1 for an exchange) is read back to exchange them. Then the record's flag byte (+35) is set to 255,
// the switch word and both per-side words cleared, each side set up (followed by match_slot_transition_apply with
// the flag byte for side 0 and 0 for side 1, and the side's unmarked byte), and the random words drawn.
void match_set_up_sides(uint32_t firstCell, uint32_t secondCell, uint32_t swapFlag, uint32_t mode,
                        ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t matchRecord = context.address + kContextMatchRecord;
    const int8_t modeByte = static_cast<int8_t>(mode);
    store<uint8_t>(swapFlag, 0);
    call_game<void>(kRandSeed, load<uint32_t>(load<uint32_t>(context.address + kContextClock) + kClockSeed));

    if (!(marked(firstCell) && marked(secondCell))) {
        bool exchange;
        if (!marked(firstCell) && !marked(secondCell)) {
            store<uint8_t>(load<uint32_t>(matchRecord) + kRecordUnmarkedBothOrNone, 1);
            exchange = load<int8_t>(firstCell + kCellMark) > load<int8_t>(secondCell + kCellMark);
        } else {
            store<uint8_t>(load<uint32_t>(matchRecord) + kRecordUnmarkedBothOrNone, 0);
            bool testSecond = false;
            if (modeByte == kModeSideOne) {
                testSecond =
                    load<int8_t>(load<uint32_t>(kModeRecordPointer) + 2) == kModeRecordExchange ||
                    load<int16_t>(load<uint32_t>(context.address + kContextClock) + kClockState) == kClockExchange;
            }
            exchange = marked(testSecond ? secondCell : firstCell);
        }
        if (exchange) store<uint8_t>(swapFlag, 1);
    }
    const uint32_t record = load<uint32_t>(matchRecord);  // read before the exchange, as the original does
    if (load<int8_t>(swapFlag) != 0) {
        const uint32_t held = firstCell;
        firstCell = secondCell;
        secondCell = held;
    }

    store<uint8_t>(record + kRecordFlag, 255);
    store<uint32_t>(kSwitchWord, 0);
    store<uint32_t>(load<uint32_t>(matchRecord) + kRecordFirstWord, 0);
    store<uint32_t>(load<uint32_t>(matchRecord) + kRecordSecondWord, 0);

    set_up_side(matchRecord, 0, firstCell, secondCell, kRecordFirstWord);
    call_game<void>(kSlotTransition, 0u, signed_byte(swapFlag));
    store<uint8_t>(load<uint32_t>(matchRecord) + kRecordFirstUnmarked, marked(firstCell) ? 0 : 1);

    set_up_side(matchRecord, 1, secondCell, firstCell, kRecordSecondWord);
    call_game<void>(kSlotTransition, 1u, 0u);
    store<uint8_t>(load<uint32_t>(matchRecord) + kRecordSecondUnmarked, marked(secondCell) ? 0 : 1);

    if (load<int8_t>(load<uint32_t>(matchRecord) + kRecordCodeA) == kCodeRandomWord) draw_random_word(kRandomWordA);
    if (load<int8_t>(load<uint32_t>(matchRecord) + kRecordCodeB) == kCodeRandomWord) draw_random_word(kRandomWordB);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0855FA, match_set_up_sides, game::competition::match_set_up_sides)