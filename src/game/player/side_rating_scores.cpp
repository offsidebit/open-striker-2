// The two helper scores of player_update_side_rating: the average of one byte over the selected options entry's
// players in the global player table, mapped to -2..2 (high averages give negative scores).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTable = 0x0C2E65BC;  // 80-byte rows, 40 bytes per options entry index
constexpr uint32_t kRowBytes = 80, kEntryBytes = 40;
constexpr uint32_t kOptionsEntryIndex = 10;    // s8 of the options record
constexpr uint32_t kOptionsCount = 11;         // u8: rows to average
constexpr uint32_t kOptionsEntries = 36, kOptionsEntrySize = 36;
constexpr uint32_t kEntryBusy = 4;             // s16 of the entry: non-zero gives 0

int32_t side_score(uint32_t byteOffset, uint32_t loopHead, ContextPointer context) {
    const uint32_t options = context_word(context, kCtxOptions);
    const int32_t entry = load<int8_t>(options + kOptionsEntryIndex);
    const int32_t count = load<uint8_t>(options + kOptionsCount);
    if (count == 0) return 0;
    if (load<int16_t>(options + kOptionsEntries + kOptionsEntrySize * static_cast<uint32_t>(entry) + kEntryBusy) != 0)
        return 0;
    int32_t sum = 0;
    const uint32_t column = kEntryBytes * static_cast<uint32_t>(entry) + byteOffset;
    if (count > 0) {
        for (int32_t row = 0;;) {
            sum += load<uint8_t>(kPlayerTable + kRowBytes * static_cast<uint32_t>(row) + column);
            ++row;
            if (row >= count) break;
            loop_back_edge(loopHead);
        }
    }
    const int32_t average = game_div(sum, count);
    int32_t level;
    if (average >= 52)
        level = game_div(average - 46, 6);
    else if (average > 48)
        level = 0;
    else
        level = game_div(average - 54, 6);
    const int32_t score = -level;
    if (!(score >= -2)) return -2;
    if (!(2 >= score)) return 2;
    return score;
}

}  // namespace

// player_side_rating_score_side0 @0C0AD088: the score of the byte +8.
int32_t side_rating_score_8(ContextPointer context) { return side_score(8, 0x0C0AD0CE, context); }

// player_side_rating_score_side1 @0C0AD160: the score of the byte +5.
int32_t side_rating_score_5(ContextPointer context) { return side_score(5, 0x0C0AD1A6, context); }

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AD088, player_side_rating_score_side0, game::player::side_rating_score_8)
VS2_GAME_FUNCTION(0x0C0AD160, player_side_rating_score_side1, game::player::side_rating_score_5)
