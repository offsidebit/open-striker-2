// The daily part of the statistics block (0x0C2DB4B4): reset when the date changes, stamped with today's date.
#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kStatsBlock = 0x0C2DB4B4;
constexpr uint32_t kRankBytesA = 582;          // one byte per team: its default rank, in two copies
constexpr uint32_t kRankBytesB = 2108;
constexpr uint32_t kTeamTable = 0x0C140BAC;    // 37 words: the default team order
constexpr uint32_t kTeamCount = 37;
constexpr uint32_t kCountersA = 620;           // 4 rows of 296 bytes, 8 bytes (four halfwords) per team
constexpr uint32_t kCounterRowBytes = 296;
constexpr uint32_t kCounterRowsEnd = 1184;
constexpr uint32_t kCountersB = 1804;          // 8 bytes per team id
constexpr uint32_t kDateStamp = 2148;          // year << 16 | month << 8 | day

constexpr uint32_t kGetClockYearMonthDay = 0x0C10A13A;  // engine_get_clock_year_month_day(&year, &month, &day)

void clear_four_halfwords(uint32_t address) {
    store<uint16_t>(address + 6, 0);
    store<uint16_t>(address + 4, 0);
    store<uint16_t>(address + 2, 0);
    store<uint16_t>(address + 0, 0);
}

// engine_store_clock_record: reads today's date, resets the default ranks and both counter tables, and stores the
// date stamp. The original keeps the two rank-byte cursors and the block in r11..r13 across the clock call.
void reset_daily_stats() {
    constexpr uint32_t kFrameBytes = 36;  // r13, r12, r11, r9, r8, pr, then year, month, day
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[32], g_cpu.r[13]);
    store<uint32_t>(frame[28], g_cpu.r[12]);
    store<uint32_t>(frame[24], g_cpu.r[11]);
    store<uint32_t>(frame[20], g_cpu.r[9]);
    store<uint32_t>(frame[16], g_cpu.r[8]);
    store<uint32_t>(frame[12], g_cpu.pr);
    const uint32_t year = frame[0], month = frame[4], day = frame[8];
    {
        LentRegister block(13, kStatsBlock), cursorB(12, kStatsBlock + kRankBytesB),
            cursorA(11, kStatsBlock + kRankBytesA);
        call_game(kGetClockYearMonthDay, year, month, day);
    }

    for (uint32_t team = 0;;) {
        const uint32_t rank = load<uint32_t>(kTeamTable + 4 * team);
        store<uint8_t>(kStatsBlock + kRankBytesA + team, static_cast<uint8_t>(rank));
        store<uint8_t>(kStatsBlock + kRankBytesB + team, static_cast<uint8_t>(rank));
        if (++team >= kTeamCount) break;
        loop_back_edge(0x0C10A250);
    }
    for (uint32_t team = 0;;) {
        for (uint32_t row = 0;;) {
            clear_four_halfwords(kStatsBlock + kCountersA + row + 8 * team);
            row += kCounterRowBytes;
            if (row >= kCounterRowsEnd) break;
            loop_back_edge(0x0C10A270);
        }
        if (++team >= kTeamCount) break;
        loop_back_edge(0x0C10A268);
    }
    for (uint32_t team = 0;;) {
        const uint32_t id = load<uint32_t>(kTeamTable + 4 * team);
        clear_four_halfwords(id * 8 + (kStatsBlock + kCountersB));
        if (++team >= kTeamCount) break;
        loop_back_edge(0x0C10A296);
    }

    const uint32_t stamp = load<uint32_t>(year) << 16 | load<uint32_t>(month) << 8 | load<uint32_t>(day);
    store<uint32_t>(kStatsBlock + kDateStamp, stamp);
}

}  // namespace
}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C10A224, engine_store_clock_record, game::save::reset_daily_stats)
