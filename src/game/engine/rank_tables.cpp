// The 37-team ranking kept in the options/statistics block: its daily recomputation and the comparison of the
// current ordering with the previous one.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "save/functions.h"
#include "save/settings_record.h"

namespace vs2::game::engine {

// compare_orderings @0C10A16C: two byte tables of 37 entries (the ranking and the previous ranking of the saved
// settings) each list the values 0..36 in some order. The function inverts both (table[value] = position) into two
// scratch tables, then fills the 37-word table at `result` with the comparison of the positions of each value: 0 when
// the value sits later in the first ordering than in the second, 1 when equal, 2 when earlier. Words +152 (integer)
// and +156 (float) of the result record are cleared as well.
// (A value outside 0..36 has no position; one that an ordering lacks counts as being at position 0.)
void compare_orderings(uint32_t result) {
    constexpr int32_t kEntryCount = 37;
    constexpr uint32_t kClearedInteger = 152, kClearedFloat = 156;
    int32_t firstInverse[kEntryCount] = {}, secondInverse[kEntryCount] = {};

    for (int32_t position = 0; position < kEntryCount; ++position) {
        const uint32_t first = save::settings().ranking[position];
        if (first < kEntryCount) firstInverse[first] = position;
        const uint32_t second = save::settings().previousRanking[position];
        if (second < kEntryCount) secondInverse[second] = position;
    }
    for (int32_t value = 0; value < kEntryCount; ++value) {
        const int32_t second_position = secondInverse[value];
        const int32_t first_position = firstInverse[value];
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

// Results per team: four categories of 296 bytes, each 37 records (indexed by team id) of four halfwords.
constexpr uint32_t kTeamResults = save::kSettingsAddress + offsetof(save::SettingsRecord, resultHistory);
constexpr uint32_t kCategoryBytes = 296;
constexpr uint32_t kCategoriesEnd = 4 * kCategoryBytes;
constexpr uint32_t kResultRecordShift = 3;
constexpr uint32_t kTeamIds = 0x0C140BAC;                 // 37 words: the team ids in their default order
constexpr int32_t kTeams = 37;
constexpr float kPercent = 100.0f;

}  // namespace

// Once per clock day: ranks the 37 teams by 100 * (sum of their records' halfword +2) / (sum of +0 - +4) over the
// four result categories (0 when the divisor is 0), best first, ties in default order; the previous ranking is kept
// for compare_orderings. The first call ever only sets the tables up.
void update_daily_ranking() {
    uint32_t year = 0, month = 0, day = 0;
    call::engine_get_clock_year_month_day(year, month, day);
    const uint32_t today = (year << 16) | (month << 8) | day;
    save::SettingsRecord& settings = save::settings();
    // (year << 16) | (month << 8) | day; 0 = never set
    const uint32_t last_update = settings.rankingDate;
    if (last_update == 0) {
        call::engine_store_clock_record();
        call::save_copy_block_crc_tail();
        return;
    }
    if (last_update == today) return;

    call::hud_copy_blocks_148_620();
    for (int32_t i = 0; i < kTeams; ++i) {   // today's records, cleared on update
        save::TeamResult& record = settings.todayResults[i];
        record.bestStreak = 0;
        record.draws = 0;
        record.wins = 0;
        record.games = 0;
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
        settings.previousRanking[i] = settings.ranking[i];
        settings.ranking[i] = static_cast<uint8_t>(teams[i]);
    }
    settings.rankingDate = today;
    call::save_copy_block_crc_tail();
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10A16C, compare_orderings, game::engine::compare_orderings)
VS2_GAME_FUNCTION(0x0C10A2D2, stats_update_daily_ranking, game::engine::update_daily_ranking)
