// Results of a four-team group: the record keeps, per group, a row of six 3-byte entries (score of the first team,
// score of the second team, outcome) for the six pairings of its teams, in the order (0,1) (2,3) (0,2) (1,3) (0,3)
// (1,2), two pairings per matchday. The record is the group record (Group in records.h): group and matchday are the
// current group and matchday, matchCursor the pairing within the matchday and sidesSwapped tells whether the two
// scores are given in the opposite order. None of these is bounded here, so the entries are reached by address.
#include <cstddef>

#include "abi.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kRowsStart = offsetof(Group, results);   // first row of the entries
constexpr uint32_t kGroupRowBytes = 18;    // six entries
constexpr uint32_t kEntryBytes = 3;
constexpr uint32_t kPairingsPerMatchday = 2;
constexpr uint32_t kEntryOutcome = 2;      // third byte of an entry
constexpr uint8_t kOutcomeFirstWins = 1, kOutcomeSecondWins = 2, kOutcomeDraw = 3;

// The address of the current pairing's entry. The record is re-read at every use, as the original does.
uint32_t current_entry(uint32_t record) {
    const Group& groups = in_game_memory<Group>(record);
    const uint32_t group = static_cast<uint32_t>(static_cast<int32_t>(groups.group));
    const uint32_t matchday = static_cast<uint32_t>(static_cast<int32_t>(groups.matchday));
    const uint32_t pairing = static_cast<uint32_t>(static_cast<int32_t>(groups.matchCursor));
    return record + kRowsStart + kGroupRowBytes * group + kEntryBytes * (kPairingsPerMatchday * matchday + pairing);
}

}  // namespace

// tournament_store_pairing_result @0C08AF46(record, score, otherScore): stores the two scores (swapped when
// sidesSwapped is set) in the current pairing's entry, with the outcome: 3 when they are equal, 1 when the first is
// higher, otherwise 2.
void store_pairing_result(uint32_t record, uint32_t score, uint32_t otherScore) {
    if (in_game_memory<Group>(record).sidesSwapped != 0) {
        const uint32_t first = score;
        score = otherScore;
        otherScore = first;
    }
    store<uint8_t>(current_entry(record), static_cast<uint8_t>(score));
    store<uint8_t>(current_entry(record) + 1, static_cast<uint8_t>(otherScore));
    const uint32_t first = score & 0xFF, second = otherScore & 0xFF;
    if (first == second) {
        store<uint8_t>(current_entry(record) + kEntryOutcome, kOutcomeDraw);
    } else if (static_cast<int32_t>(first) > static_cast<int32_t>(second)) {
        store<uint8_t>(current_entry(record) + kEntryOutcome, kOutcomeFirstWins);
    } else {
        store<uint8_t>(current_entry(record) + kEntryOutcome, kOutcomeSecondWins);
    }
}

// tournament_pairing_outcome @0C089AD4(record, group, first, second): the outcome stored for the pairing of teams `first` and
// `second` in `group`, seen from `first`: 1 and 2 are exchanged when the pairing lists them the other way round. Only
// pairings already played count: the record's position (8 * matchday + group) must be beyond the pairing's own
// (8 * its matchday + `group`). 0 when no such pairing exists.
int32_t pairing_outcome(uint32_t record, uint32_t group, uint32_t first, uint32_t second) {
    constexpr uint32_t kPairTable = 0x0C192BD8;  // signed bytes: the team numbers of the six pairings
    constexpr int32_t kPairingCount = 6;
    constexpr int32_t kPosition = 8;  // matchday weight against the group number

    const int32_t firstTeam = static_cast<int8_t>(first);
    const int32_t secondTeam = static_cast<int8_t>(second);
    const Group& groups = in_game_memory<Group>(record);
    const int32_t position = kPosition * groups.matchday + groups.group;
    for (int32_t pairing = 0; pairing < kPairingCount; ++pairing) {
        const int32_t pairingPosition = static_cast<int32_t>(
            static_cast<uint32_t>(kPosition * (pairing / static_cast<int32_t>(kPairingsPerMatchday))) + group);
        if (!(position > pairingPosition)) continue;
        const uint32_t teams = kPairTable + 2 * static_cast<uint32_t>(pairing);
        const int32_t lowTeam = load<int8_t>(teams), highTeam = load<int8_t>(teams + 1);
        const uint32_t entry =
            record + kRowsStart + kGroupRowBytes * group + kEntryBytes * static_cast<uint32_t>(pairing);
        const int32_t outcome = load<int8_t>(entry + kEntryOutcome);
        if (lowTeam == firstTeam && highTeam == secondTeam) return outcome;
        if (highTeam == firstTeam && lowTeam == secondTeam) {
            if (outcome == kOutcomeFirstWins) return kOutcomeSecondWins;
            return outcome == kOutcomeSecondWins ? kOutcomeFirstWins : outcome;
        }
    }
    return 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08AF46, tournament_store_pairing_result, game::competition::store_pairing_result)
VS2_GAME_FUNCTION(0x0C089AD4, tournament_pairing_outcome, game::competition::pairing_outcome)
