// Bookkeeping statistics kept in the global block at 0C2DB4B4.
//
// These look like the operator's play statistics (counts per pair of
// selections, a histogram of durations, running totals); the functions are
// never called in the reference run, and which game values feed them is not
// established, so fields are named after their layout.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

class PlayStats : public GuestRecord {
public:
    static constexpr uint32_t kAddress = 0x0C2DB4B4;
    PlayStats() : GuestRecord(kAddress) {}

    // Two tables of 8-byte entries indexed by a byte; each entry starts with
    // two 16-bit counters (+0 and +2).
    uint32_t table1_entry(uint32_t index) const { return at(0x116) + 8 * index; }
    uint32_t table2_entry(uint32_t index) const { return at(0x70C) + 8 * index; }

    // Duration histogram: 15 16-bit buckets from +0x74.
    uint32_t duration_bucket(uint32_t bucket) const { return at(0x74) + 2 * bucket; }
    uint32_t duration_total() const { return at(0x50); }    // u32 sum
    uint32_t duration_max() const { return at(0x58); }      // u32, unsigned compare
    uint32_t duration_min() const { return at(0x5C); }      // u32, 0 = none yet

    uint32_t total1() const { return at(0x48); }    // u32
    uint32_t total2() const { return at(0x4C); }    // u32

    // Per finished session of a side (record_session).
    uint32_t seed_copy() const { return at(0x44); }                  // u32: the random seed when last sealed
    uint32_t commit_counter() const { return at(0x70); }  // u32: one taken per seal, a commit adds it back
    uint32_t sessions() const { return at(0xC4); }  // u32
    uint32_t sessions_of(int32_t selection) const { return at(0xC8) + 2 * static_cast<uint32_t>(selection); }  // u16
    uint32_t best_count() const { return at(0x98); }  // u16
    uint32_t count_bucket(uint32_t bucket) const { return at(0x9A) + 2 * bucket; }  // u16, 16 buckets
    // u16 at +6 of a table entry: the best count of that selection.
    static constexpr uint32_t kEntryBest = 6;

    // The save image (save/save_block.cpp): from +56, with its CRC-16 halfword at +60.
    uint32_t image() const { return at(56); }
    uint32_t image_crc() const { return at(60); }
    static constexpr uint32_t kImageBytes = 2224;
};

void increment16(uint32_t address) { store<uint16_t>(address, static_cast<uint16_t>(load<uint16_t>(address) + 1)); }

}  // namespace

// stat_count_pair: counts one occurrence of the pair (first, second) in both
// tables: the first's two counters and the second's first counter. Each
// counter is read and written in turn, so first == second counts twice.
void count_pair(uint8_t first, uint8_t second) {
    const PlayStats stats;
    for (const uint32_t table : {stats.table1_entry(0), stats.table2_entry(0)}) {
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
    const PlayStats stats;

    int32_t bucket = 0;
    for (uint32_t limit = kFirstLimit; bucket < kLastBucket && duration > limit; limit += kStep) ++bucket;
    increment16(stats.duration_bucket(static_cast<uint32_t>(bucket)));

    store<uint32_t>(stats.duration_total(), load<uint32_t>(stats.duration_total()) + duration);
    const uint32_t minimum = load<uint32_t>(stats.duration_min());
    if (minimum == 0 || duration < minimum) store<uint32_t>(stats.duration_min(), duration);
    if (duration > load<uint32_t>(stats.duration_max())) store<uint32_t>(stats.duration_max(), duration);
}

// stat_add_totals: adds to the two running totals.
void add_totals(uint32_t amount1, uint32_t amount2) {
    const PlayStats stats;
    store<uint32_t>(stats.total1(), load<uint32_t>(stats.total1()) + amount1);
    store<uint32_t>(stats.total2(), load<uint32_t>(stats.total2()) + amount2);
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
    constexpr uint32_t kExpandedImageBytes = 2 * PlayStats::kImageBytes;
    constexpr uint32_t kImageCrc = 0x0C0768C0;  // util_crc16_block(image)
    constexpr uint32_t kExpandImage = 0x0C0F92A4;  // util_copy_words_shift16(source, first word, bytes)
    const PlayStats stats;
    const auto slot = [&context, side]() { return match::MatchRecord(context).slot_at(side & 0xFF); };

    const int32_t selection = load<int8_t>(slot() + kSlotSelection);
    store<uint32_t>(stats.sessions(), load<uint32_t>(stats.sessions()) + 1);
    increment16(stats.sessions_of(selection));

    const int32_t count = load<uint8_t>(slot() + kSlotCount);
    if (count != 0) {
        if (count > load<uint16_t>(stats.best_count())) {
            store<uint16_t>(stats.best_count(), static_cast<uint16_t>(count));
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
        increment16(stats.count_bucket(static_cast<uint32_t>(bucket)));
        const uint32_t entry = 8 * static_cast<uint32_t>(selection) + PlayStats::kEntryBest;
        if (count > load<uint16_t>(stats.table2_entry(0) + entry)) {
            store<uint16_t>(stats.table1_entry(0) + entry, static_cast<uint16_t>(count));
            store<uint16_t>(stats.table2_entry(0) + entry, static_cast<uint16_t>(count));
        }
    }

    store<uint32_t>(stats.commit_counter(), load<uint32_t>(stats.commit_counter()) - 1);
    store<uint32_t>(stats.seed_copy(), load<uint32_t>(kRandomSeed));
    // Saved r13 and pr.
    GuestFrame frame(8);
    store<uint16_t>(stats.image_crc(), static_cast<uint16_t>(call_game<uint32_t>(kImageCrc, stats.image())));
    copy_words_unrolled(kImageBackup, stats.image(), PlayStats::kImageBytes);  // mem_copy_words_unrolled
    call_game(kExpandImage, stats.image(), 0u, kExpandedImageBytes);
}

// team_stat_clear_one_team @0C0E8930: clears team `team`'s 80-byte block of the team statistics table (rows of 80
// bytes, 0C2E65BC; gfx/team_stats_panel.cpp) with mem_fill_u32, a tail call. The original pushes the argument for a
// moment: the word below the stack pointer keeps it.
void clear_team_stats(uint32_t team) {
    constexpr uint32_t kTeamStats = 0x0C2E65BC, kBlockBytes = 80;
    constexpr uint32_t kFillWords = 0x0C10CD8E;   // mem_fill_u32(destination, value, bytes)
    store<uint32_t>(g_cpu.r[15] - 4, team);
    tail_call_game(kFillWords, kTeamStats + (((team << 2) + team) << 4), 0u, kBlockBytes);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C076C5C, stat_count_pair, game::match::count_pair)
VS2_GAME_FUNCTION(0x0C076CB4, stat_record_duration, game::match::record_duration)
VS2_GAME_FUNCTION(0x0C076E0A, stat_add_totals, game::match::add_totals)
VS2_GAME_FUNCTION(0x0C076CFE, stat_record_session, game::match::record_session)
VS2_GAME_FUNCTION(0x0C0E8930, team_stat_clear_one_team, game::match::clear_team_stats)
