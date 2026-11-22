// Random choice of the two teams of a match the game sets up by itself (ids 0..36; 32..36 are the five teams the
// statistics block's unlock bits enable). Which pool the pair comes from depends on the date of the console's
// clock, on a mode of the context's record at +52 and on a fixed-pair index.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kReadDate = 0x0C10A13A;   // engine_get_clock_year_month_day(&year, &month, &day), BCD
constexpr uint32_t kDayOfWeek = 0x0C10A0A8;  // util_bcd_weekday(year, month, day) -> 0 = Sunday .. 6 = Saturday
constexpr uint32_t kRandomFloat = 0x0C10AA1C;  // rand_float_abs(): [0, 1), from the context's generator

// Pools of nine-team rows: one for the first quarter of the year (and years = 1 mod 4), one for Saturdays.
constexpr uint32_t kSpringRows = 0x0C1350D2, kSpringRowCount = 6;
constexpr uint32_t kSaturdayRows = 0x0C135108, kSaturdayRowCount = 3;
constexpr uint32_t kRowLength = 9;
constexpr uint32_t kNoTeam = 255;          // empty place of a spring row
constexpr int32_t kLastSpringMonth = 3;
constexpr int32_t kSaturday = 6;

// A fixed pair (two bytes) per index, used when the context's mode asks for it.
constexpr uint32_t kCtxModeRecord = 52;    // word: record whose halfword +4 is the mode
constexpr uint32_t kModeHalf = 4;
constexpr int16_t kModeFixedPair = 1;
constexpr uint32_t kFixedPairIndex = 0x0C25B758;  // word
constexpr uint32_t kFixedPairs = 0x0C135070;
constexpr int32_t kFixedPairCount = 49;

// Statistics block word +48: bits 0, 4, 3, 2, 1 unlock teams 32, 33, 34, 35, 36.
constexpr uint32_t kUnlockFlags = 0x0C2DB4B4 + 48;
constexpr uint32_t kBonusTeamBits[] = {1, 16, 8, 4, 2};
constexpr int32_t kFirstBonusTeam = 32;
constexpr int32_t kLastTeam = 36;
constexpr int32_t kFallbackTeam = 2;       // replaces a duplicate (or 0 when the first team already is 2)

float random_unit() { return call_game<float>(kRandomFloat); }

// Random index below `count`, truncated from `count` * random_unit().
uint32_t random_below(float count) { return op_ftrc(random_unit() * count); }

// Re-rolls a bonus team whose unlock bit is clear to one of the 32 regular teams.
void reroll_locked(uint32_t team_address) {
    const uint32_t flags = load<uint32_t>(kUnlockFlags);
    for (int32_t i = 0; i < 5; ++i) {
        if ((flags & kBonusTeamBits[i]) != 0) continue;
        if (load<uint8_t>(team_address) != kFirstBonusTeam + i) continue;
        const float regular_teams = static_cast<float>(kFirstBonusTeam);
        store<uint8_t>(team_address, static_cast<uint8_t>(op_ftrc(random_unit() * regular_teams)));
        return;
    }
}

void clamp_team(uint32_t team_address) {
    const int32_t team = load<uint8_t>(team_address);
    if (team > kLastTeam || !(team >= 0)) store<uint8_t>(team_address, 0);
}

}  // namespace

// Stores two different team ids to `first` and `second` (they are re-read from memory for every test, as in the
// original).
void pick_team_pair(uint32_t first, uint32_t second, ContextPointer context) {
    GuestFrame frame(52);  // six saved registers, fr12, fr14, fr15, the return address and the date words
    const uint32_t year = frame[0], month = frame[4], day = frame[8];
    call_game<uint32_t>(kReadDate, year, month, day);
    const int32_t weekday = call_game<int32_t>(kDayOfWeek, load<uint32_t>(year), load<uint32_t>(month),
                                               load<uint32_t>(day));
    const int32_t bcd_year = load<int32_t>(year);
    const int32_t decimal_year = game_div(bcd_year, 16) * 10 + (bcd_year & 0xF);
    store<int32_t>(year, decimal_year);
    const float row_length = static_cast<float>(kRowLength);

    if (!(load<int32_t>(month) > kLastSpringMonth) || (decimal_year & 3) == 1) {
        // A random row of the spring pool, two different places that are not empty.
        uint32_t a, b;
        do {
            const uint32_t row =
                kSpringRows + kRowLength * (random_below(static_cast<float>(kSpringRowCount)) & 0xFF);
            store<int8_t>(first, load<int8_t>(row + random_below(row_length)));
            store<int8_t>(second, load<int8_t>(row + random_below(row_length)));
            a = load<uint8_t>(first);
            b = load<uint8_t>(second);
        } while (a == b || a == kNoTeam || b == kNoTeam);
        return;
    }

    if (weekday == kSaturday) {
        do {
            const uint32_t row =
                kSaturdayRows + kRowLength * (random_below(static_cast<float>(kSaturdayRowCount)) & 0xFF);
            store<int8_t>(first, load<int8_t>(row + random_below(row_length)));
            store<int8_t>(second, load<int8_t>(row + random_below(row_length)));
        } while (load<int8_t>(second) == load<int8_t>(first));
        return;
    }

    const uint32_t mode_record = load<uint32_t>(context.address + kCtxModeRecord);
    if (load<int16_t>(mode_record + kModeHalf) == kModeFixedPair && load<int32_t>(kFixedPairIndex) >= 0 &&
        load<int32_t>(kFixedPairIndex) < kFixedPairCount) {
        store<int8_t>(first, load<int8_t>(kFixedPairs + 2 * load<uint32_t>(kFixedPairIndex)));
        store<int8_t>(second, load<int8_t>(kFixedPairs + 2 * load<uint32_t>(kFixedPairIndex) + 1));
        return;
    }

    // Any regular team or unlocked bonus team: the pick is out of 32 + the number of unlock bits set, locked
    // picks are re-rolled among the regular teams, and a duplicate second team is replaced.
    const uint32_t flags = load<uint32_t>(kUnlockFlags);
    int32_t choices = kFirstBonusTeam;
    for (const uint32_t bit : kBonusTeamBits) {
        if ((flags & bit) != 0) ++choices;
    }
    const float choice_count = static_cast<float>(choices);
    store<uint8_t>(first, static_cast<uint8_t>(op_ftrc(choice_count * random_unit())));
    store<uint8_t>(second, static_cast<uint8_t>(op_ftrc(choice_count * random_unit())));
    reroll_locked(first);
    reroll_locked(second);
    clamp_team(first);
    clamp_team(second);
    if (load<int8_t>(second) == load<int8_t>(first)) {
        store<uint8_t>(second, load<uint8_t>(first) == kFallbackTeam ? 0 : kFallbackTeam);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0A515C, rand_pick_team_pair, game::engine::pick_team_pair)
