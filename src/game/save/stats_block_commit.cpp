// The game's statistics block at 0C2DB4B4 (the team ranking tables live in it, engine/rank_tables.cpp): the
// counting of a played game and the commit of the block after an update (stamp, CRC, copy to the save image).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kStatsBlock = 0x0C2DB4B4;

// Two tables of 8-byte per-team records (halfwords +0 and +4 count games), and the total game count.
constexpr uint32_t kTeamGamesA = 278;
constexpr uint32_t kTeamGamesB = 1804;
constexpr uint32_t kTotalGames = 148;   // word
constexpr uint32_t kTeamRecordShift = 3;

// The saved part of the block, from +56: a stamp word at +68 and the CRC halfword at +60.
constexpr uint32_t kSavedPart = 56;
constexpr uint32_t kCrcField = 60;
constexpr uint32_t kStampField = 68;
constexpr uint32_t kStampSource = 0x0C2CB0E8;   // word copied into the stamp field
constexpr uint32_t kSaveImage = 0x0C2D8338;     // the copy of the saved part
constexpr uint32_t kSavedBytes = 2224;
constexpr uint32_t kCrc16 = 0x0C0768C0;         // util_crc16_block(block) -> CRC
constexpr uint32_t kCopyShift16 = 0x0C0F92A4;   // util_copy_words_shift16(source, 0, 4448)
constexpr uint32_t kCopyShift16Count = 4448;

void increment_u16(uint32_t address) { store<uint16_t>(address, static_cast<uint16_t>(load<int16_t>(address) + 1)); }

}  // namespace

// save_bump_counter_278 @0C076BB0: counts a game between teams `first` and `second` (signed bytes): halfwords +0
// and +4 of both teams' records in the two tables (278 and 1804), then the total word +148, each incremented in
// the original's order (the same team twice is counted twice).
void count_team_game(uint32_t first, uint32_t second) {
    const uint32_t a = signed_index(static_cast<int8_t>(first)) << kTeamRecordShift;
    const uint32_t b = signed_index(static_cast<int8_t>(second)) << kTeamRecordShift;
    for (const uint32_t table : {kStatsBlock + kTeamGamesA, kStatsBlock + kTeamGamesB}) {
        increment_u16(table + a);
        increment_u16(table + a + 4);
        increment_u16(table + b);
        increment_u16(table + b + 4);
    }
    store<uint32_t>(kStatsBlock + kTotalGames, load<uint32_t>(kStatsBlock + kTotalGames) + 1);
}

// save_copy_block_crc_tail @0C076B0C: stamps the block's saved part (word +68 from 0C2CB0E8), stores its CRC at
// +60, copies the 2224 bytes from +56 to the save image 0C2D8338 (mem_copy_words_unrolled), and tail-calls
// util_copy_words_shift16(block + 56, 0, 4448).
uint32_t commit_stats_block() {
    constexpr uint32_t saved = kStatsBlock + kSavedPart;
    {
        GuestFrame frame(8);   // r13 and pr
        store<uint32_t>(kStatsBlock + kStampField, load<uint32_t>(kStampSource));
        const uint32_t crc = call_game<uint32_t>(kCrc16, saved);
        store<uint16_t>(kStatsBlock + kCrcField, static_cast<uint16_t>(crc));
        copy_words_unrolled(kSaveImage, saved, kSavedBytes);
    }
    return tail_call_game<uint32_t>(kCopyShift16, saved, 0u, kCopyShift16Count);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C076BB0, save_bump_counter_278, game::save::count_team_game)
VS2_GAME_FUNCTION(0x0C076B0C, save_copy_block_crc_tail, game::save::commit_stats_block)
