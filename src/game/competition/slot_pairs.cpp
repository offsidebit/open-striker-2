// Match set-up from the cells (a mark byte and a team code byte) that name the teams of a slot, and the byte pairs a
// slot record keeps for its current mode. The mode (0..4) is a signed byte of the record and picks one of five
// places: four tables of 4-byte entries indexed by a second signed byte of the record (modes 0, 1, 2 and 4) or a
// single entry at +74 (mode 3). Each entry holds two pairs of bytes, one after the other. Any other mode reads the
// pairs from a fallback place.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kEntryBytes = 4;      // two pairs of two bytes
constexpr uint32_t kSecondPair = 2;      // offset of an entry's second pair
constexpr int32_t kModeFirstTable = 0;
constexpr int32_t kModeSecondTable = 1;
constexpr int32_t kModeThirdTable = 2;
constexpr int32_t kModeSingleEntry = 3;
constexpr int32_t kModeFourthTable = 4;
constexpr uint32_t kFirstTable = 12;
constexpr uint32_t kSecondTable = 44;
constexpr uint32_t kThirdTable = 60;
constexpr uint32_t kFourthTable = 68;
constexpr uint32_t kSingleEntry = 74;

// Finds the pair entry for `mode`; false when the mode has none. The table index byte (at `indexOffset`) is read
// only for the modes that use a table.
bool find_entry(uint32_t record, int32_t mode, uint32_t indexOffset, uint32_t& entry) {
    const auto indexed = [&](uint32_t table) {
        const int32_t index = load<int8_t>(record + indexOffset);
        return record + table + kEntryBytes * static_cast<uint32_t>(index);
    };
    switch (mode) {
    case kModeFirstTable: entry = indexed(kFirstTable); return true;
    case kModeSecondTable: entry = indexed(kSecondTable); return true;
    case kModeThirdTable: entry = indexed(kThirdTable); return true;
    case kModeSingleEntry: entry = record + kSingleEntry; return true;
    case kModeFourthTable: entry = indexed(kFourthTable); return true;
    default: return false;
    }
}

void copy_pair(uint32_t destination, uint32_t source) {
    store<uint8_t>(destination, static_cast<uint8_t>(load<int8_t>(source)));
    store<uint8_t>(destination + 1, static_cast<uint8_t>(load<int8_t>(source + 1)));
}

}  // namespace

// competition_read_slot_pairs @0C086AE4: mode byte at +3, table index byte at +0. Copies the entry's first pair to `first` and its
// second pair to `second`. For a mode without an entry the first pair is the record's own two bytes at +0 and the
// second pair is read from `fallbackSecond`.
void read_slot_pairs(uint32_t record, uint32_t first, uint32_t second, uint32_t fallbackSecond) {
    constexpr uint32_t kModeByte = 3, kIndexByte = 0;
    uint32_t entry = 0;
    const bool found = find_entry(record, load<int8_t>(record + kModeByte), kIndexByte, entry);
    const uint32_t firstSource = found ? entry : record;
    const uint32_t secondSource = found ? entry + kSecondPair : fallbackSecond;
    copy_pair(first, firstSource);
    copy_pair(second, secondSource);
}

// competition_read_slot_pairs_alt @0C086B56: the same with the mode byte at +4 and the table index byte at +1; a mode without an entry
// reads both pairs from the same place at +72 (the original's second pair does not follow the first).
void read_slot_pairs_alt(uint32_t record, uint32_t first, uint32_t second) {
    constexpr uint32_t kModeByte = 4, kIndexByte = 1, kDefaultPair = 72;
    uint32_t entry = 0;
    const bool found = find_entry(record, load<int8_t>(record + kModeByte), kIndexByte, entry);
    const uint32_t firstSource = found ? entry : record + kDefaultPair;
    const uint32_t secondSource = found ? entry + kSecondPair : record + kDefaultPair;
    copy_pair(first, firstSource);
    copy_pair(second, secondSource);
}

// competition_start_slot_pairs @0C086032(entry): the side recorded in the context's +12 record (signed byte +10) gets the pair
// (0, entry byte +1) and the other side the pair (112, the entry's byte at +2 + signed byte +0), both written to a
// local array of two pairs. Then both side slot records are initialised, the entry's first byte is stored at +11 of
// the +12 record, the listed flags are cleared and match_set_up_sides gets the two pairs (and, as a third argument, the
// local word before them) with the side index.
void start_slot_pairs(uint32_t entry, ContextPointer context) {
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;       // match_init_slot_record(side)
    constexpr uint32_t kClearListedFlags = 0x0C085A70;     // player_clear_listed_flags()
    constexpr uint32_t kCheckPairs = 0x0C0855FA;           // match_set_up_sides(first pair, second pair, word, side)
    constexpr uint32_t kContextSlotsRecord = 12;           // context word: record with the side (+10) and mode (+11)
    constexpr uint32_t kRecordSide = 10, kRecordMode = 11;
    constexpr uint32_t kEntryMode = 0, kEntryByte = 1, kEntryTable = 2;
    constexpr uint8_t kOtherPairCode = 112;
    constexpr uint32_t kPairsOffset = 4, kSecondPairOffset = 2;
    constexpr uint32_t kFrameBytes = 24;    // three saved registers, the return address and 8 bytes of locals
    constexpr uint32_t kSideCount = 2;

    const GuestFrame frame(kFrameBytes);
    const uint32_t pairs = frame[kPairsOffset];
    const int32_t side = load<int8_t>(load<uint32_t>(context.address + kContextSlotsRecord) + kRecordSide);
    const uint32_t ownPair = pairs + 2 * static_cast<uint32_t>(side);
    store<uint8_t>(ownPair, 0);
    store<uint8_t>(ownPair + 1, static_cast<uint8_t>(load<int8_t>(entry + kEntryByte)));
    const uint32_t otherPair = pairs + 2 * (1u ^ static_cast<uint32_t>(side));
    store<uint8_t>(otherPair, kOtherPairCode);
    const int32_t tableIndex = load<int8_t>(entry + kEntryMode);
    store<uint8_t>(otherPair + 1,
                   static_cast<uint8_t>(load<int8_t>(entry + kEntryTable + static_cast<uint32_t>(tableIndex))));
    for (uint32_t index = 0; index < kSideCount; ++index) call_game<void>(kInitSlotRecord, index);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotsRecord);
    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(load<int8_t>(entry + kEntryMode)));
    call_game<void>(kClearListedFlags);
    call_game<void>(kCheckPairs, pairs, pairs + kSecondPairOffset, frame[0], static_cast<uint32_t>(side));
}

// competition_start_round_match @0C087E2C(record, _, _, fallbackSecond): starts a match of a knockout round. The round's two pairs
// (read_slot_pairs) name the teams by their id, the second byte of a pair; both side slot records are initialised,
// the record's byte +3 is stored at +11 of the context's +12 record, match_set_up_sides sets the match up from the two
// pairs, the record's swap byte (+5) and its mode byte (+6), and the listed flags are cleared. When both teams are
// found among the record's 16 two-byte cells at +12 (the last cell with the id wins) their 10-byte rows of the table
// at +80 are copied into byte +14 of the ten outfield players of each side, the two sides exchanged when the swap
// byte is set. The original passes the fourth argument it was entered with on to read_slot_pairs.
void start_round_match(uint32_t record, uint32_t /*unused*/, uint32_t /*unused*/, uint32_t fallbackSecond,
                       ContextPointer context) {
    constexpr uint32_t kReadPairs = 0x0C086AE4;            // read_slot_pairs(record, &first, &second, fallback)
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;       // match_init_slot_record(side)
    constexpr uint32_t kClearListedFlags = 0x0C085A70;     // player_clear_listed_flags()
    constexpr uint32_t kSetUpMatch = 0x0C0855FA;           // match_set_up_sides(first pair, second pair, swap flag, mode)
    constexpr uint32_t kContextMatchRecord = 12, kMatchRecordByte11 = 11;
    constexpr uint32_t kContextPlayers = 108;              // context: player pointers, one word per player
    constexpr uint32_t kPlayerByte14 = 14;
    constexpr uint32_t kRecordByte3 = 3, kRecordSwap = 5, kRecordMode = 6;
    constexpr uint32_t kCells = 12, kCellCount = 16, kCellBytes = 2, kCellTeam = 1;
    constexpr uint32_t kRows = 80, kRowBytes = 10;
    constexpr uint32_t kSecondSidePlayers = 11;            // index of the second side's first player
    constexpr uint32_t kFrameBytes = 24;                   // three saved registers, the return address, 8 bytes
    constexpr uint32_t kFirstPairOffset = 4, kSecondPairOffset = 0;
    constexpr int32_t kNotFound = -1;

    const GuestFrame frame(kFrameBytes);
    const uint32_t firstPair = frame[kFirstPairOffset], secondPair = frame[kSecondPairOffset];
    call_game<void>(kReadPairs, record, firstPair, secondPair, fallbackSecond);
    call_game<void>(kInitSlotRecord, 0u);
    call_game<void>(kInitSlotRecord, 1u);
    const uint32_t matchRecord = load<uint32_t>(context.address + kContextMatchRecord);
    store<uint8_t>(matchRecord + kMatchRecordByte11, static_cast<uint8_t>(load<int8_t>(record + kRecordByte3)));
    int32_t firstTeam = kNotFound, secondTeam = kNotFound;
    for (uint32_t cell = 0; cell < kCellCount; ++cell) {
        const uint32_t team = record + kCells + kCellBytes * cell + kCellTeam;
        if (load<int8_t>(firstPair + kCellTeam) == load<int8_t>(team)) firstTeam = static_cast<int32_t>(cell);
        if (load<int8_t>(secondPair + kCellTeam) == load<int8_t>(team)) secondTeam = static_cast<int32_t>(cell);
    }
    call_game<void>(kSetUpMatch, firstPair, secondPair, record + kRecordSwap,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kRecordMode))));
    call_game<void>(kClearListedFlags);
    if (firstTeam == kNotFound || secondTeam == kNotFound) return;

    uint32_t firstRow = record + kRows + kRowBytes * static_cast<uint32_t>(firstTeam);
    uint32_t secondRow = record + kRows + kRowBytes * static_cast<uint32_t>(secondTeam);
    const auto player = [&](uint32_t index) {
        return load<uint32_t>(context.address + kContextPlayers + 4 * index + 4);
    };
    for (uint32_t index = 0; index < kRowBytes; ++index) {
        const bool swapped = load<int8_t>(record + kRecordSwap) != 0;
        const uint32_t firstPlayer = player(swapped ? index + kSecondSidePlayers : index);
        const uint32_t secondPlayer = player(swapped ? index : index + kSecondSidePlayers);
        store<uint8_t>(firstPlayer + kPlayerByte14, static_cast<uint8_t>(load<int8_t>(firstRow++)));
        store<uint8_t>(secondPlayer + kPlayerByte14, static_cast<uint8_t>(load<int8_t>(secondRow++)));
    }
}

// competition_play_unattended_rounds @0C086D2A(record, _, _, fallbackSecond): plays out knockout rounds that need no human player. While the
// record's round byte (+3) is at most 4 and the first byte of both pairs read for it (read_slot_pairs) is 112 ('p',
// the mark of an unattended team), the match record's byte +11 becomes the round number plus one (at most 3), the
// teams (the second bytes of the pairs) play a contest against the competition record, whose result goes to
// sub_0c086be2, and sub_0c086cfa advances the round before the next pair is read. The competition record's byte
// +161 is cleared first. The fourth argument reaches read_slot_pairs only for the first call: the second call
// passes along whatever the callees left in that register, as the original does (it is only read for a round byte
// outside 0..4).
void play_unattended_rounds(uint32_t record, uint32_t /*unused*/, uint32_t /*unused*/, uint32_t fallbackSecond,
                            ContextPointer context) {
    constexpr uint32_t kReadPairs = 0x0C086AE4;            // read_slot_pairs(record, &first, &second, fallback)
    constexpr uint32_t kResolveContest = 0x0C10952E;       // match_resolve_contest(competition, a, b): 0 when a wins
    constexpr uint32_t kStoreRoundResult = 0x0C086BE2;     // sub_0c086be2(record, contest result)
    constexpr uint32_t kAdvanceRound = 0x0C086CFA;         // sub_0c086cfa(record)
    constexpr uint32_t kCompetitionPointer = 0x0C2E4B74;   // word: address of the competition record
    constexpr uint32_t kCompetitionRules = 161;            // competition record, byte
    constexpr uint32_t kContextMatchRecord = 12, kMatchRecordRound = 11;
    constexpr uint32_t kRecordRound = 3;
    constexpr int32_t kLastRound = 4, kMaxMatchRound = 3;
    constexpr int8_t kUnattendedMark = 112;
    constexpr uint32_t kFrameBytes = 32;                   // six saved registers, the return address, 8 bytes
    constexpr uint32_t kFirstPairOffset = 4, kSecondPairOffset = 0, kPairTeam = 1;

    const GuestFrame frame(kFrameBytes);
    const uint32_t firstPair = frame[kFirstPairOffset], secondPair = frame[kSecondPairOffset];
    store<uint8_t>(load<uint32_t>(kCompetitionPointer) + kCompetitionRules, 0);
    if (!(load<int8_t>(record + kRecordRound) > kLastRound)) {
        call_game<void>(kReadPairs, record, firstPair, secondPair, fallbackSecond);
    }
    while (!(load<int8_t>(record + kRecordRound) > kLastRound) && load<int8_t>(firstPair) == kUnattendedMark &&
           load<int8_t>(secondPair) == kUnattendedMark) {
        const uint32_t matchRecordAddress = context.address + kContextMatchRecord;
        store<uint8_t>(load<uint32_t>(matchRecordAddress) + kMatchRecordRound,
                       static_cast<uint8_t>(load<int8_t>(record + kRecordRound) + 1));
        const int32_t round = load<uint8_t>(load<uint32_t>(matchRecordAddress) + kMatchRecordRound);
        if (round > kMaxMatchRound) {
            store<uint8_t>(load<uint32_t>(matchRecordAddress) + kMatchRecordRound, kMaxMatchRound);
        }
        const uint32_t firstTeam = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(firstPair + kPairTeam)));
        const uint32_t secondTeam = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(secondPair + kPairTeam)));
        const int32_t winner = call_game<int32_t>(kResolveContest, load<uint32_t>(kCompetitionPointer), firstTeam,
                                                  secondTeam);
        call_game<void>(kStoreRoundResult, record, static_cast<uint32_t>(winner));
        call_game<void>(kAdvanceRound, record);
        if (load<int8_t>(record + kRecordRound) > kLastRound) return;
        call_game<void>(kReadPairs, record, firstPair, secondPair, g_cpu.r[7]);
    }
}

namespace {

// One side of competition_assign_match_sides: the match record's per-side words depend on the side's team code (the second byte of
// its cell): 38 and 39 are special codes, 3 raises the side's own word to 8.
void set_up_side(uint32_t matchRecord, uint32_t slot, uint32_t cell, uint32_t ownWord) {
    constexpr uint32_t kRecordFlag = 35, kRecordValue = 34;
    constexpr uint32_t kRecordFirstWord = 64, kRecordSecondWord = 100;
    constexpr uint32_t kSpecialCodePointer = 0x0C2E48E0, kSpecialCodeBase = 30;
    constexpr uint32_t kSwitchWord = 0x0C2855CC;
    constexpr int8_t kCodeFull = 38, kCodeHalf = 39, kCodeThree = 3;
    constexpr uint32_t kFullValue = 264, kHalfValue = 72, kThreeValue = 8;
    constexpr uint32_t kTeamCode = 1;
    constexpr uint32_t kSetSlotValue = 0x0C0AC1FC;   // match_set_slot_value(slot, value)

    const auto record = [&] { return load<uint32_t>(matchRecord); };
    const int8_t code = load<int8_t>(cell + kTeamCode);
    bool special = true;
    if (code == kCodeFull) {
        store<uint32_t>(record() + kRecordFirstWord, kFullValue);
        store<uint32_t>(record() + kRecordSecondWord, kFullValue);
    } else if (code == kCodeHalf) {
        store<uint32_t>(kSwitchWord, 1);
        store<uint32_t>(record() + kRecordFirstWord, kHalfValue);
        store<uint32_t>(record() + kRecordSecondWord, kHalfValue);
    } else {
        special = false;
    }
    if (special) {
        store<uint8_t>(load<uint32_t>(kSpecialCodePointer) + kSpecialCodeBase + slot, kCodeFull);
        store<uint8_t>(record() + kRecordFlag, static_cast<uint8_t>(slot));
        store<uint8_t>(record() + kRecordValue, 0);
        call_game<void>(kSetSlotValue, slot,
                        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record() + kRecordValue))));
    } else {
        if (load<int8_t>(cell + kTeamCode) == kCodeThree) store<uint32_t>(record() + ownWord, kThreeValue);
        const int32_t teamCode = load<int8_t>(cell + kTeamCode);
        call_game<void>(kSetSlotValue, slot, static_cast<uint32_t>(teamCode));
    }
}

}  // namespace

// competition_assign_match_sides @0C085898(firstCell, secondCell): gives the two sides of a match to the two cells ({mark, team code}
// bytes; the mark 112 is 'p'). The sides may be exchanged first:
//  * both cells marked: no exchange;
//  * neither marked: the match record's byte +8 becomes 1 and the cell with the smaller mark goes first;
//  * one marked: byte +8 becomes 0 and the cells are exchanged when the tested cell is the marked one. On side 1
//    (match record byte +10) the tested cell is the second one when the mode record at 0C2DA628 has 1 at +2 or the
//    context's clock record has 7 at +8, otherwise it is the first.
// The record's per-side words (+64 / +100), its flag byte (+35, set to 255 first) and the word at 0C2855CC are then
// set from each cell's team code and sub_0c0ac1fc / sub_0c0ac22c tell the slot records; bytes +60 and +96 say
// whether the first and second cell are unmarked.
void assign_match_sides(uint32_t firstCell, uint32_t secondCell, ContextPointer context) {
    constexpr uint32_t kRand = 0x0C0275C0;                 // rand_seed(seed)
    constexpr uint32_t kUpdateSlotRoles = 0x0C0AC22C;      // match_update_slot_roles(slot)
    constexpr uint32_t kModeRecordPointer = 0x0C2DA628;
    constexpr uint32_t kSwitchWord = 0x0C2855CC;
    constexpr uint32_t kContextMatchRecord = 12, kContextClock = 52, kClockSeed = 44, kClockMode = 8;
    constexpr uint32_t kRecordPairing = 8, kRecordSide = 10, kRecordFlag = 35;
    constexpr uint32_t kRecordFirstWord = 64, kRecordSecondWord = 100;
    constexpr uint32_t kRecordFirstUnmarked = 60, kRecordSecondUnmarked = 96;
    constexpr uint32_t kModeByte = 2;
    constexpr int8_t kMark = 112;
    constexpr int16_t kClockModeSpecial = 7;
    constexpr uint32_t kFrameBytes = 36;                   // seven saved registers, the return address, 8 bytes

    const GuestFrame frame(kFrameBytes);
    const uint32_t matchRecord = context.address + kContextMatchRecord;
    const int32_t side = load<int8_t>(load<uint32_t>(matchRecord) + kRecordSide);
    call_game<void>(kRand, load<uint32_t>(load<uint32_t>(context.address + kContextClock) + kClockSeed));
    const auto marked = [](uint32_t cell) { return load<int8_t>(cell) == kMark; };

    bool exchange = false;
    if (!(marked(firstCell) && marked(secondCell))) {
        if (!marked(firstCell) && !marked(secondCell)) {
            store<uint8_t>(load<uint32_t>(matchRecord) + kRecordPairing, 1);
            exchange = load<int8_t>(firstCell) > load<int8_t>(secondCell);
        } else {
            store<uint8_t>(load<uint32_t>(matchRecord) + kRecordPairing, 0);
            if (side == 1 && (load<int8_t>(load<uint32_t>(kModeRecordPointer) + kModeByte) == 1 ||
                              load<int16_t>(load<uint32_t>(context.address + kContextClock) + kClockMode) ==
                                  kClockModeSpecial)) {
                exchange = marked(secondCell);
            } else {
                exchange = marked(firstCell);
            }
        }
    }
    if (exchange) {
        const uint32_t held = firstCell;
        firstCell = secondCell;
        secondCell = held;
    }

    store<uint8_t>(load<uint32_t>(matchRecord) + kRecordFlag, 255);
    store<uint32_t>(kSwitchWord, 0);
    store<uint32_t>(load<uint32_t>(matchRecord) + kRecordFirstWord, 0);
    store<uint32_t>(load<uint32_t>(matchRecord) + kRecordSecondWord, 0);
    set_up_side(matchRecord, 0, firstCell, kRecordFirstWord);
    store<uint8_t>(load<uint32_t>(matchRecord) + kRecordFirstUnmarked, marked(firstCell) ? 0 : 1);
    set_up_side(matchRecord, 1, secondCell, kRecordSecondWord);
    call_game<void>(kUpdateSlotRoles, 0u);
    call_game<void>(kUpdateSlotRoles, 1u);
    store<uint8_t>(load<uint32_t>(matchRecord) + kRecordSecondUnmarked, marked(secondCell) ? 0 : 1);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C086AE4, competition_read_slot_pairs, game::competition::read_slot_pairs)
VS2_GAME_FUNCTION(0x0C086B56, competition_read_slot_pairs_alt, game::competition::read_slot_pairs_alt)
VS2_GAME_FUNCTION(0x0C086032, competition_start_slot_pairs, game::competition::start_slot_pairs)
VS2_GAME_FUNCTION(0x0C087E2C, competition_start_round_match, game::competition::start_round_match)
VS2_GAME_FUNCTION(0x0C086D2A, competition_play_unattended_rounds, game::competition::play_unattended_rounds)
VS2_GAME_FUNCTION(0x0C085898, competition_assign_match_sides, game::competition::assign_match_sides)