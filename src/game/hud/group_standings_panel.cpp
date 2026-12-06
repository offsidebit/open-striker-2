// One group's box of the group standings screen (drawn eight times by hud_draw_bordered_stat_panel, 0C08BB5A, which
// is still generated): the group's four teams in the order of their rank (byte +12 of each team's 13-byte record at
// 0C25AC20), each row fading in as the screen's progress counter passes 40 * row + 20. The first two rows (the teams
// that go through) use their own sprite sets.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kTeamRecords = 0x0C25AC20;       // 13 bytes a team; +12 = rank in its group
constexpr uint32_t kTeamRecordBytes = 13, kRankField = 12;

// s16 sprite tables, indexed by the entry's team code, its mark and the blink phase.
constexpr uint32_t kQualifiedNames = 0x0C192BE4, kQualifiedMarks = 0x0C192C84, kQualifiedBlink = 0x0C192D04;
constexpr uint32_t kQualifiedUnattendedBlink = 0x0C192D0C;
constexpr uint32_t kOtherNames = 0x0C192C34, kOtherMarks = 0x0C192CC4, kOtherBlink = 0x0C192D08;
constexpr uint32_t kOtherUnattendedBlink = 0x0C192D10;
constexpr uint32_t kQualifiedUnattended = 20240, kOtherUnattended = 20239;
constexpr int32_t kUnattended = 'p';

// The record: from +15, 8 bytes a group, 2 per team {mark, team code}.
constexpr uint32_t kGroupEntries = 15, kGroupBytes = 8;
constexpr int32_t kTeamsPerGroup = 4, kGroupsPerLine = 4, kQualifiers = 2;

constexpr uint32_t kClockObject = 52;
constexpr float kRowDepth = 0x1.0385c4p-9f;   // 0x3B01C2E2

int32_t byte_at(uint32_t address) { return load<int8_t>(address); }
uint32_t asset_at(uint32_t table, int32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(index))));
}

// The low bits of `value` (mask + 1 a power of two) with its sign kept, as the compiler's signed modulo does.
int32_t signed_low_bits(int32_t value, uint32_t mask) {
    const uint32_t v = static_cast<uint32_t>(value);
    return static_cast<int32_t>(value >= 0 ? (v & mask) : 0u - ((0u - v) & mask));
}

}  // namespace

// hud_draw_group_standings (0C08B850): group `group` (0..7, four a line) of `record`, `progress` frames into the
// screen.
void draw_group_standings(uint32_t record, int32_t group, int32_t progress, ContextPointer context) {
    SavedMacl macl;
    // r8..r13, fr12..fr15, pr, MACL and 48 bytes of locals; the two 4-byte tables indexed by rank stay in it.
    constexpr uint32_t kFrameBytes = 96, kTeamByRank = 44, kEntryByRank = 40;
    GuestFrame frame(kFrameBytes);
    const uint32_t team_by_rank = frame[kTeamByRank], entry_by_rank = frame[kEntryByRank];

    float x = 16.0f;
    {
        const float column_step = 152.0f;
        x = column_step * static_cast<float>(signed_low_bits(group, kGroupsPerLine - 1)) + x;   // fmac
    }
    const float top = group > 3 ? 260.0f : 100.0f;

    const uint32_t entries = record + kGroupEntries + kGroupBytes * static_cast<uint32_t>(group);
    uint32_t team_record[kTeamsPerGroup];
    for (int32_t i = 0; i < kTeamsPerGroup; ++i) {
        const int32_t team = byte_at(entries + 2 * static_cast<uint32_t>(i) + 1);
        team_record[i] = kTeamRecords + static_cast<uint32_t>(team * static_cast<int32_t>(kTeamRecordBytes));
        store<uint8_t>(team_by_rank + static_cast<uint32_t>(byte_at(team_record[i] + kRankField)),
                       static_cast<uint8_t>(team));
    }
    for (int32_t i = 0; i < kTeamsPerGroup; ++i) {
        store<uint8_t>(entry_by_rank + static_cast<uint32_t>(byte_at(team_record[i] + kRankField)),
                       static_cast<uint8_t>(i));
    }

    const float name_x = x + 8.0f, mark_x = x + 72.0f, blink_x = x + 120.0f;
    const float one = 1.0f;
    for (int32_t rank = 0; rank < kTeamsPerGroup; ++rank) {
        // The blink phase: (clock + 16 * group) / 16, odd or even.
        int32_t ticks = static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kClockObject) + 44) +
                                             16 * static_cast<uint32_t>(group));
        if (ticks < 0) ticks = static_cast<int32_t>(static_cast<uint32_t>(ticks) + 15);
        const int32_t blink = signed_low_bits(ticks >> 4, 1);

        const uint32_t entry = record + kGroupEntries +
                               2 * static_cast<uint32_t>(byte_at(entry_by_rank + static_cast<uint32_t>(rank)) +
                                                         4 * group);
        const int32_t mark = byte_at(entry), code = byte_at(entry + 1);
        const int32_t row_start = rank * 40;
        if (!(progress > row_start + 20)) continue;

        float alpha = static_cast<float>(progress - row_start - 20) / 20.0f;
        if (alpha > one) alpha = one;
        float y = top;
        {
            const float row_step = 24.0f;
            y = row_step * static_cast<float>(rank) + y;   // fmac
        }
        y = y + 56.0f;

        const auto draw = [&](uint32_t asset, float at_x) {
            call_game(kDrawSpriteAlpha, asset, at_x, y, one, one, kRowDepth, alpha);
        };
        if (rank < kQualifiers) {
            draw(asset_at(kQualifiedNames, code), name_x);
            if (mark == kUnattended) {
                draw(kQualifiedUnattended, mark_x);
                draw(asset_at(kQualifiedUnattendedBlink, blink), blink_x);
            } else {
                draw(asset_at(kQualifiedMarks, mark), mark_x);
                draw(asset_at(kQualifiedBlink, blink), blink_x);
            }
        } else {
            draw(asset_at(kOtherNames, code), name_x);
            if (mark == kUnattended) {
                draw(kOtherUnattended, mark_x);
                draw(asset_at(kOtherUnattendedBlink, blink), blink_x);
            } else {
                draw(asset_at(kOtherMarks, mark), mark_x);
                draw(asset_at(kOtherBlink, blink), blink_x);
            }
        }
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08B850, hud_draw_group_standings, game::hud::draw_group_standings)
