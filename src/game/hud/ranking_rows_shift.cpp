// The daily ranking's history (stats_update_daily_ranking): four rows of 296 bytes from 0C2DB4B4 + 620, each with
// an 8-byte record per team. Before a new day is recorded every row moves one down and row 0 takes today's
// records (0C2DB4B4 + 1804).
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "save/settings_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kTeamIndices = 0x0C140BAC;   // 37 words: the record index of each team
constexpr uint32_t kTeamIndicesBytes = 148;
constexpr uint32_t kHistory = offsetof(save::SettingsRecord, resultHistory);
constexpr uint32_t kToday = offsetof(save::SettingsRecord, todayResults);
constexpr uint32_t kRowBytes = 296, kRecordBytes = 8;
constexpr int32_t kLastRow = 3;

}  // namespace

// hud_copy_blocks_148_620: from row 3 down to row 0, copies each team's record from the row above (row 0: from
// today's records) with mem_copy_words_then_low_bytes. T is left clear.
void shift_ranking_rows() {
    const uint32_t teamIndicesEnd = kTeamIndices + kTeamIndicesBytes;
    const uint32_t keptTeamIndices = kTeamIndices;
    for (int32_t row = kLastRow;;) {
        const uint32_t rowOffsetKept = multiply_32(static_cast<uint32_t>(row), kRowBytes);
        const uint32_t rowOffset = multiply_32(static_cast<uint32_t>(row - 1), kRowBytes);
        for (uint32_t team = keptTeamIndices;;) {
            const uint32_t destination =
                save::kSettingsAddress + kHistory + rowOffsetKept + load<uint32_t>(team) * kRecordBytes;
            const uint32_t source =
                row == 0 ? save::kSettingsAddress + kToday + load<uint32_t>(team) * kRecordBytes
                         : save::kSettingsAddress + kHistory + rowOffset + load<uint32_t>(team) * kRecordBytes;
            call::mem_copy_words_then_low_bytes(destination, source, kRecordBytes);
            team += 4;
            if (team >= teamIndicesEnd) break;
        }
        if (--row < 0) break;
    }
    g_cpu.t = 0;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10A6D8, hud_copy_blocks_148_620, game::hud::shift_ranking_rows)
