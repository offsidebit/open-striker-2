// Two initialisers of a team's statistics entries (the two 0x28-byte entries of team_stat_address, one
// per side of the match record): the colour byte and the rating bytes.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSideCount = 2;
constexpr uint32_t kColorByte = 9;                 // entry: u8 result of the meter function
constexpr uint32_t kFirstRatingByte = 6;           // entry: u8 copied from the side's record
constexpr uint32_t kShareByte = 7;                 // entry: u8 percentage of two counters
constexpr uint32_t kSecondShareByte = 8;           // entry: u8 percentage of two counters

constexpr uint32_t kSideRecordA = 76, kSideRecordB = 80;   // controller: the two sides' records
constexpr uint32_t kRecordByteAt932 = 932;         // side record: s32 counter; the byte at its address is copied
constexpr uint32_t kRecordTotalA = 932, kRecordPartA = 936;     // side record: s32 pair
constexpr uint32_t kRecordTotalB = 940, kRecordPartB = 944;     // side record: s32 pair
constexpr int32_t kPercentA = 100, kPercentB = 50;

}  // namespace

// team_init_colors @0C0E8B1A: for both entries of `team`, stores the result of hud_team_row_rating(team, side) (the
// meter value for the team and that side) in the entry's colour byte.
void team_init_colors(uint32_t team) {
    constexpr uint32_t kMeterValue = 0x0C0CD338;     // hud_team_row_rating(team, side)
    GuestFrame frame(16);    // two saved registers, pr and a local
    for (uint32_t side = 0; side < kSideCount; ++side) {
        const uint32_t result = call_game<uint32_t>(kMeterValue, team, side);
        store<uint8_t>(team_stat_address(team, side) + kColorByte, static_cast<uint8_t>(result));
    }
}

// team_init_ratings @0C0E8A82: for both entries of `team`, copies a byte out of each side's record (at the
// address in the controller's +76 / +80 plus 932), then stores two percentages: 100 * part / total of the
// pair at +936/+932 and 50 * part / total of the pair at +944/+940, through the game's float division.
// MACL is saved around the multiplications as the original does.
void team_init_ratings(uint32_t team, ContextPointer context) {
    const SavedMacl macl;
    const uint32_t sideRecords[kSideCount] = {kSideRecordA, kSideRecordB};
    for (uint32_t side = 0; side < kSideCount; ++side) {
        const uint32_t entry = team_stat_address(team, side);
        const uint32_t record = load<uint32_t>(context.address + sideRecords[side]);
        store<uint8_t>(entry + kFirstRatingByte, static_cast<uint8_t>(load<int8_t>(record + kRecordByteAt932)));
    }
    const auto percent = [&](uint32_t side, int32_t scale, uint32_t totalOffset, uint32_t partOffset,
                             uint32_t byteOffset) {
        const uint32_t record = load<uint32_t>(context.address + sideRecords[side]);
        const int32_t scaled = static_cast<int32_t>(static_cast<uint32_t>(load<int32_t>(record + partOffset)) *
                                                    static_cast<uint32_t>(scale));
        const int32_t share = game_div(scaled, load<int32_t>(record + totalOffset));
        store<uint8_t>(team_stat_address(team, side) + byteOffset, static_cast<uint8_t>(share));
    };
    for (uint32_t side = 0; side < kSideCount; ++side) {
        percent(side, kPercentA, kRecordTotalA, kRecordPartA, kShareByte);
    }
    for (uint32_t side = 0; side < kSideCount; ++side) {
        percent(side, kPercentB, kRecordTotalB, kRecordPartB, kSecondShareByte);
    }
}

// team_init_match_stats @0C0E8588: initialises a team's statistics: the possession, rating and colour
// initialisers run in turn (team_stat_record_time, team_calc_possession_pct, and the two above), then the match
// record's bytes at +42 and +78 are copied into the two entries' byte +10 (the second entry's +10 is
// entry 0's +50).
void team_init_match_stats(uint32_t team, ContextPointer context) {
    constexpr uint32_t kInitPartA = 0x0C0E8968;        // team_stat_record_time(team)
    constexpr uint32_t kCalcPossession = 0x0C0E8A34;   // team_calc_possession_pct(team)
    constexpr uint32_t kInitRatings = 0x0C0E8A82;      // team_init_ratings(team)
    constexpr uint32_t kInitColors = 0x0C0E8B1A;       // team_init_colors(team)
    constexpr uint32_t kMatchRecord = 12;              // controller: the match record
    constexpr uint32_t kFirstByte = 42, kSecondByte = 78;   // match record: s8 each
    constexpr uint32_t kEntryByte = 10;                // statistics entry: s8
    {
        GuestFrame frame(8);    // r13 and pr
        call_game(kInitPartA, team);
        call_game(kCalcPossession, team);
        call_game(kInitRatings, team);
        call_game(kInitColors, team);
    }
    const uint32_t record = load<uint32_t>(context.address + kMatchRecord);
    store<uint8_t>(team_stat_address(team, 0) + kEntryByte, static_cast<uint8_t>(load<int8_t>(record + kFirstByte)));
    store<uint8_t>(team_stat_address(team, 1) + kEntryByte, static_cast<uint8_t>(load<int8_t>(record + kSecondByte)));
}
}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E8B1A, team_init_colors, game::match::team_init_colors)
VS2_GAME_FUNCTION(0x0C0E8A82, team_init_ratings, game::match::team_init_ratings)
VS2_GAME_FUNCTION(0x0C0E8588, team_init_match_stats, game::match::team_init_match_stats)
