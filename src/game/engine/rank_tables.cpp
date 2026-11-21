// The 37-team ranking kept in the options/statistics block: its daily recomputation and the comparison of the
// current ordering with the previous one.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// compare_orderings @0C10A16C: two byte tables of 37 entries (at +582 and +2108 of the options block) each list
// the values 0..36 in some order. The function inverts both (table[value] = position) into two scratch tables on
// the stack, then fills the 37-word table at `result` with the comparison of the positions of each value: 0 when the
// value sits later in the first ordering than in the second, 1 when equal, 2 when earlier. Words +152 (integer)
// and +156 (float) of the result record are cleared as well.
//
// The scratch tables are written through the guest stack at the original depth: a byte outside 0..36 in the
// source tables writes past them, exactly as the original did, and unwritten entries read whatever the stack holds.
void compare_orderings(uint32_t result) {
    constexpr uint32_t kOptionsBlock = 0x0C2DB4B4;
    constexpr uint32_t kFirstOrdering = kOptionsBlock + 582;
    constexpr uint32_t kSecondOrdering = kOptionsBlock + 2108;
    constexpr int32_t kEntryCount = 37;
    constexpr uint32_t kFrameBytes = 20 + 296;       // five saved registers and the two scratch tables
    constexpr uint32_t kSecondInverse = 0;           // inverse of the second ordering
    constexpr uint32_t kFirstInverse = 148;          // inverse of the first ordering
    constexpr uint32_t kClearedInteger = 152, kClearedFloat = 156;
    GuestFrame frame(kFrameBytes);

    for (int32_t position = 0; position < kEntryCount; ++position) {
        const uint32_t first = load<uint8_t>(kFirstOrdering + position);
        store<int32_t>(frame[kFirstInverse] + 4 * first, position);
        const uint32_t second = load<uint8_t>(kSecondOrdering + position);
        store<int32_t>(frame[kSecondInverse] + 4 * second, position);
    }
    for (int32_t value = 0; value < kEntryCount; ++value) {
        const int32_t second_position = load<int32_t>(frame[kSecondInverse] + 4 * value);
        const int32_t first_position = load<int32_t>(frame[kFirstInverse] + 4 * value);
        int32_t order;
        if (first_position < second_position) {
            order = 2;
        } else if (first_position == second_position) {
            order = 1;
        } else {
            order = 0;
        }
        store<int32_t>(result + 4 * value, order);
    }
    store<int32_t>(result + kClearedInteger, 0);
    store<float>(result + kClearedFloat, 0.0f);
}


namespace {

constexpr uint32_t kStatsBlock = 0x0C2DB4B4;
constexpr uint32_t kCurrentRanking = kStatsBlock + 582;    // 37 team ids, best first
constexpr uint32_t kPreviousRanking = kStatsBlock + 2108;  // the ranking before the last update
constexpr uint32_t kRankingDate = kStatsBlock + 2148;      // word: (year << 16) | (month << 8) | day; 0 = never set
// Results per team: four categories of 296 bytes, each 37 records (indexed by team id) of four halfwords.
constexpr uint32_t kTeamResults = kStatsBlock + 620;
constexpr uint32_t kCategoryBytes = 296;
constexpr uint32_t kCategoriesEnd = 4 * kCategoryBytes;
constexpr uint32_t kResultRecordShift = 3;
constexpr uint32_t kClearedResults = kStatsBlock + 1804;  // one more 296-byte block of records, cleared on update
constexpr uint32_t kTeamIds = 0x0C140BAC;                 // 37 words: the team ids in their default order
constexpr int32_t kTeams = 37;
constexpr float kPercent = 100.0f;

constexpr uint32_t kReadDate = 0x0C10A13A;     // engine_get_clock_year_month_day(&year, &month, &day)
constexpr uint32_t kResetRanking = 0x0C10A224;  // sub_0c10a224: first-time set-up of the ranking tables
constexpr uint32_t kBeforeUpdate = 0x0C10A6D8;  // sub_0c10a6d8
constexpr uint32_t kAfterUpdate = 0x0C076B0C;   // sub_0c076b0c

}  // namespace

// Once per clock day: ranks the 37 teams by 100 * (sum of their records' halfword +2) / (sum of +0 - +4) over the
// four result categories (0 when the divisor is 0), best first, ties in default order; the previous ranking is kept
// for compare_orderings. The first call ever only sets the tables up.
void update_daily_ranking() {
    GuestFrame frame(340);  // five saved registers, the return address, the date words and two 37-entry tables
    const uint32_t year = frame[4], month = frame[8], day = frame[12];
    call_game<uint32_t>(kReadDate, year, month, day);
    const uint32_t today = (load<uint32_t>(year) << 16) | (load<uint32_t>(month) << 8) | load<uint32_t>(day);
    const uint32_t last_update = load<uint32_t>(kRankingDate);
    if (last_update == 0) {
        call_game<void>(kResetRanking);
        call_game<void>(kAfterUpdate);
        return;
    }
    if (last_update == today) return;

    call_game<void>(kBeforeUpdate);
    for (uint32_t offset = 0; offset < kCategoryBytes; offset += 8) {
        const uint32_t record = kClearedResults + offset;
        store<uint16_t>(record + 6, 0);
        store<uint16_t>(record + 4, 0);
        store<uint16_t>(record + 2, 0);
        store<uint16_t>(record, 0);
    }

    float ratings[kTeams];
    uint32_t teams[kTeams];
    for (int32_t i = 0; i < kTeams; ++i) {
        const uint32_t id_address = kTeamIds + 4 * static_cast<uint32_t>(i);
        teams[i] = load<uint32_t>(id_address);
        uint32_t numerator = 0, denominator = 0;
        for (uint32_t category = 0; category < kCategoriesEnd; category += kCategoryBytes) {
            const uint32_t record = kTeamResults + category + (load<uint32_t>(id_address) << kResultRecordShift);
            denominator += load<uint16_t>(record) - load<uint16_t>(record + 4);
            numerator += load<uint16_t>(record + 2);
        }
        ratings[i] = denominator == 0 ? 0.0f
                                      : static_cast<float>(static_cast<int32_t>(numerator)) /
                                            static_cast<float>(static_cast<int32_t>(denominator)) * kPercent;
    }

    // Insertion sort, best first; a team only moves past strictly lower ratings.
    for (int32_t i = 1; i < kTeams; ++i) {
        const uint32_t team = teams[i];
        const float rating = ratings[i];
        int32_t j = i - 1;
        for (; j >= 0 && rating > ratings[j]; --j) {
            ratings[j + 1] = ratings[j];
            teams[j + 1] = teams[j];
        }
        ratings[j + 1] = rating;
        teams[j + 1] = team;
    }

    for (int32_t i = 0; i < kTeams; ++i) {
        store<int8_t>(kPreviousRanking + i, load<int8_t>(kCurrentRanking + i));
        store<uint8_t>(kCurrentRanking + i, static_cast<uint8_t>(teams[i]));
    }
    store<uint32_t>(kRankingDate, today);
    call_game<void>(kAfterUpdate);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10A16C, compare_orderings, game::engine::compare_orderings)
VS2_GAME_FUNCTION(0x0C10A2D2, stats_update_daily_ranking, game::engine::update_daily_ranking)
