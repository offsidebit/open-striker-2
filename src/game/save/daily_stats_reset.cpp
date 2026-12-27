// The daily part of the saved settings record's statistics: reset when the date changes, stamped with today's date.
#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "save/settings_record.h"

namespace vs2::game::save {
namespace {

// One byte per team: its default rank, in two copies.
constexpr uint32_t kRankBytesA = offsetof(SettingsRecord, ranking);
constexpr uint32_t kRankBytesB = offsetof(SettingsRecord, previousRanking);
constexpr uint32_t kTeamTable = 0x0C140BAC;    // 37 words: the default team order
constexpr uint32_t kTeamCount = 37;
// 4 rows of 296 bytes, 8 bytes (four halfwords) per team.
constexpr uint32_t kCountersA = offsetof(SettingsRecord, resultHistory);
constexpr uint32_t kCounterRowBytes = 296;
constexpr uint32_t kCounterRowsEnd = 1184;
constexpr uint32_t kCountersB = offsetof(SettingsRecord, todayResults);   // 8 bytes per team id

void clear_four_halfwords(uint32_t address) {
    store<uint16_t>(address + 6, 0);
    store<uint16_t>(address + 4, 0);
    store<uint16_t>(address + 2, 0);
    store<uint16_t>(address + 0, 0);
}

}  // namespace

// engine_store_clock_record: reads today's date, resets the default ranks and both counter tables, and stores the
// date stamp. The original keeps the two rank-byte cursors and the block in r11..r13 across the clock call.
void reset_daily_stats() {
    uint32_t year = 0, month = 0, day = 0;
    {
        LentRegister block(13, kSettingsAddress), cursorB(12, kSettingsAddress + kRankBytesB),
            cursorA(11, kSettingsAddress + kRankBytesA);
        call::engine_get_clock_year_month_day(year, month, day);
    }

    for (uint32_t team = 0;;) {
        const uint32_t rank = load<uint32_t>(kTeamTable + 4 * team);
        settings().ranking[team] = static_cast<uint8_t>(rank);
        settings().previousRanking[team] = static_cast<uint8_t>(rank);
        if (++team >= kTeamCount) break;
    }
    for (uint32_t team = 0;;) {
        for (uint32_t row = 0;;) {
            clear_four_halfwords(kSettingsAddress + kCountersA + row + 8 * team);
            row += kCounterRowBytes;
            if (row >= kCounterRowsEnd) break;
        }
        if (++team >= kTeamCount) break;
    }
    for (uint32_t team = 0;;) {
        const uint32_t id = load<uint32_t>(kTeamTable + 4 * team);
        clear_four_halfwords(id * 8 + (kSettingsAddress + kCountersB));
        if (++team >= kTeamCount) break;
    }

    const uint32_t stamp = year << 16 | month << 8 | day;
    settings().rankingDate = stamp;   // year << 16 | month << 8 | day
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C10A224, engine_store_clock_record, game::save::reset_daily_stats)
