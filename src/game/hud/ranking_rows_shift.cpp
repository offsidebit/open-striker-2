// The daily ranking's history (stats_update_daily_ranking): four rows of 296 bytes from 0C2DB4B4 + 620, each with
// an 8-byte record per team. Before a new day is recorded every row moves one down and row 0 takes today's
// records (0C2DB4B4 + 1804).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kTeamIndices = 0x0C140BAC;   // 37 words: the record index of each team
constexpr uint32_t kTeamIndicesBytes = 148;
constexpr uint32_t kStats = 0x0C2DB4B4;
constexpr uint32_t kHistory = 620, kToday = 1804;
constexpr uint32_t kRowBytes = 296, kRecordBytes = 8;
constexpr int32_t kLastRow = 3;
constexpr uint32_t kCopyWords = 0x0C10CDD0;     // mem_copy_words_then_low_bytes(destination, source, bytes)

}  // namespace

// hud_copy_blocks_148_620: from row 3 down to row 0, copies each team's record from the row above (row 0: from
// today's records) with mem_copy_words_then_low_bytes. MACL is saved and restored; T is left clear.
void shift_ranking_rows() {
    const SavedMacl savedMacl;
    GuestFrame frame(48);   // r8..r13, pr, macl and four locals
    store<uint32_t>(frame[4], kTeamIndices + kTeamIndicesBytes);
    store<uint32_t>(frame[0], kTeamIndices);
    for (int32_t row = kLastRow;;) {
        store<uint32_t>(frame[12], multiply_32(static_cast<uint32_t>(row), kRowBytes));
        store<uint32_t>(frame[8], multiply_32(static_cast<uint32_t>(row - 1), kRowBytes));
        for (uint32_t team = load<uint32_t>(frame[0]);;) {
            const uint32_t destination =
                kStats + kHistory + load<uint32_t>(frame[12]) + load<uint32_t>(team) * kRecordBytes;
            const uint32_t source =
                row == 0 ? kStats + kToday + load<uint32_t>(team) * kRecordBytes
                         : kStats + kHistory + load<uint32_t>(frame[8]) + load<uint32_t>(team) * kRecordBytes;
            call_game(kCopyWords, destination, source, kRecordBytes);
            team += 4;
            if (team >= load<uint32_t>(frame[4])) break;
            loop_back_edge(0x0C10A710);
        }
        if (--row < 0) break;
        loop_back_edge(0x0C10A6FA);
    }
    g_cpu.t = 0;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10A6D8, hud_copy_blocks_148_620, game::hud::shift_ranking_rows)
