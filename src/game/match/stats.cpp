// Bookkeeping statistics kept in the saved settings record (save/settings_record.h).
//
// These look like the operator's play statistics (counts per pair of
// selections, a histogram of durations, running totals); the functions are
// never called in the reference run, and which game values feed them is not
// established, so fields are named after their layout.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "save/functions.h"
#include "save/settings_record.h"

namespace vs2::game::match {
namespace {

// Two tables of the saved settings with an 8-byte entry per team, indexed by a byte; each entry starts with two
// 16-bit counters (+0 and +2). The index is not bounded, so the entries stay addresses.
constexpr uint32_t kTeamTotals = save::kSettingsAddress + offsetof(save::SettingsRecord, teamTotals);
constexpr uint32_t kTodayResults = save::kSettingsAddress + offsetof(save::SettingsRecord, todayResults);
constexpr uint32_t kSessionsByTeam = save::kSettingsAddress + offsetof(save::SettingsRecord, sessionsByTeam);  // u16
// u16 at +6 of a table entry: the best count of that selection.
constexpr uint32_t kEntryBest = offsetof(save::TeamResult, bestStreak);

// The save image (save/save_block.cpp): from imageMagic to the end of the record.
constexpr uint32_t kImage = save::kSettingsAddress + offsetof(save::SettingsRecord, imageMagic);
constexpr uint32_t kImageBytes = sizeof(save::SettingsRecord) - offsetof(save::SettingsRecord, imageMagic);

void increment16(uint32_t address) { store<uint16_t>(address, static_cast<uint16_t>(load<uint16_t>(address) + 1)); }

}  // namespace

// stat_count_pair: counts one occurrence of the pair (first, second) in both
// tables: the first's two counters and the second's first counter. Each
// counter is read and written in turn, so first == second counts twice.
void count_pair(uint8_t first, uint8_t second) {
    for (const uint32_t table : {kTeamTotals, kTodayResults}) {
        increment16(table + 8 * first + 2);
        increment16(table + 8 * first);
        increment16(table + 8 * second);
    }
}

// stat_record_duration: records a duration. Buckets are one step wide above a first
// limit (bucket 0: up to 7200, bucket 1: up to 10800, ...; the last bucket
// takes everything longer); 3600 per step suggests frames at 60 Hz, i.e. one
// minute (an inference). Also keeps the sum, minimum and maximum.
void record_duration(uint32_t duration) {
    constexpr uint32_t kFirstLimit = 7200;
    constexpr uint32_t kStep = 3600;
    constexpr int32_t kLastBucket = 14;
    save::SettingsRecord& stats = save::settings();

    int32_t bucket = 0;
    for (uint32_t limit = kFirstLimit; bucket < kLastBucket && duration > limit; limit += kStep) ++bucket;
    ++stats.playTimeBuckets[bucket];

    stats.playTimeTotal += duration;
    const uint32_t minimum = stats.playTimeMin;
    if (minimum == 0 || duration < minimum) stats.playTimeMin = duration;
    if (duration > stats.playTimeMax) stats.playTimeMax = duration;
}

// stat_add_totals: adds to the two running totals.
void add_totals(uint32_t amount1, uint32_t amount2) {
    save::SettingsRecord& stats = save::settings();
    stats.total72 += amount1;
    stats.total76 += amount2;
}

// stat_record_session: counts a finished session of match slot `side`: one more session in all and for the slot's
// selection (its state byte, +8), and - when the slot's count (+6) is not zero - that count's bucket (one per
// count up to 9, then 10..29 in steps of 5, then 30..39, 40..49 and 50 or more), the overall best and the
// selection's best (kept in both tables). Then the save image is sealed: the commit counter is decremented, the
// random seed copied in, the CRC recomputed, the image copied to its backup at 0C2D8338 and expanded into the
// words at 0C2E68B4.
void record_session(ContextPointer context, uint32_t side) {
    constexpr uint32_t kSlotSelection = 0x08;  // s8
    constexpr uint32_t kSlotCount = 0x06;  // u8
    constexpr uint32_t kRandomSeed = 0x0C2CB0E8;
    constexpr uint32_t kImageBackup = 0x0C2D8338;
    constexpr uint32_t kExpandedImageBytes = 2 * kImageBytes;
    save::SettingsRecord& stats = save::settings();
    const auto slot = [&context, side]() { return match::MatchRecord(context).slot_at(side & 0xFF); };

    const int32_t selection = load<int8_t>(slot() + kSlotSelection);
    ++stats.sessions;
    increment16(kSessionsByTeam + 2 * static_cast<uint32_t>(selection));

    const int32_t count = load<uint8_t>(slot() + kSlotCount);
    if (count != 0) {
        if (count > stats.bestStreak) {
            stats.bestStreak = static_cast<uint16_t>(count);
        }
        int32_t bucket;
        if (count < 10) {
            bucket = count - 1;
        } else if (count < 30) {
            bucket = game_div(count - 10, 5) + 9;
        } else if (count < 40) {
            bucket = 13;
        } else if (count < 50) {
            bucket = 14;
        } else {
            bucket = 15;
        }
        ++stats.streakBuckets[bucket];
        const uint32_t entry = 8 * static_cast<uint32_t>(selection) + kEntryBest;
        if (count > load<uint16_t>(kTodayResults + entry)) {
            store<uint16_t>(kTeamTotals + entry, static_cast<uint16_t>(count));
            store<uint16_t>(kTodayResults + entry, static_cast<uint16_t>(count));
        }
    }

    --stats.commitBalance;
    stats.sealSeed = load<uint32_t>(kRandomSeed);
    stats.imageCrc = static_cast<uint16_t>(call::util_crc16_block(kImage));
    copy_words_unrolled(kImageBackup, kImage, kImageBytes);  // mem_copy_words_unrolled
    call::util_copy_words_shift16(kImage, 0u, kExpandedImageBytes);
}

// team_stat_clear_one_team @0C0E8930: clears team `team`'s 80-byte block of the team statistics table (rows of 80
// bytes, 0C2E65BC; gfx/team_stats_panel.cpp) with mem_fill_u32, a tail call.
void clear_team_stats(uint32_t team) {
    constexpr uint32_t kTeamStats = 0x0C2E65BC, kBlockBytes = 80;
    call::mem_fill_u32.tail(kTeamStats + (((team << 2) + team) << 4), 0u, kBlockBytes);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C076C5C, stat_count_pair, game::match::count_pair)
VS2_GAME_FUNCTION(0x0C076CB4, stat_record_duration, game::match::record_duration)
VS2_GAME_FUNCTION(0x0C076E0A, stat_add_totals, game::match::add_totals)
VS2_GAME_FUNCTION(0x0C076CFE, stat_record_session, game::match::record_session)
VS2_GAME_FUNCTION(0x0C0E8930, team_stat_clear_one_team, game::match::clear_team_stats)
