// The players of both teams ranked by their level records, and the per-frame line-up update that walks them in that
// order.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kTeams = 2;
constexpr int32_t kTeamSize = 11;
constexpr uint32_t kListBytes = 4 * kTeamSize;   // one 11-word list per team

// The options record (context +0x0C) has a 36-byte block per team from +0x24; its s8 +0x08 is the team's code.
constexpr uint32_t kCtxOptions = 0x0C;
constexpr uint32_t kOptionsTeamBlocks = 0x24, kOptionsTeamBlockSize = 36, kTeamBlockCode = 0x08;

constexpr uint32_t kLevelRecordSets = 0x0C1651BC;  // per team code: 11 level records of 14 bytes
constexpr uint32_t kLevelRecordSize = 14;
constexpr uint32_t kFavouredPlayers = 0x0C12E7FC;  // 3 bytes per team code; the first is a player index
constexpr uint32_t kFavouredBonus = 1000000;

int32_t team_code(ContextPointer context, int32_t team) {
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    return load<int8_t>(options + kOptionsTeamBlocks + kOptionsTeamBlockSize * static_cast<uint32_t>(team) +
                        kTeamBlockCode);
}

// The product of (level + 1) over the record's seven 2-bit levels (see ai_apply_level_table for the layout).
uint32_t level_product(uint32_t record) {
    uint32_t product = bitfield_extract_s16(record, 0x0002) + 1;
    product *= bitfield_extract_s16(record, 0x0202) + 1;
    product *= bitfield_extract_s16(record, 0x0402) + 1;
    product *= (static_cast<uint32_t>(load<int8_t>(record + 1)) & 3) + 1;
    product *= bitfield_extract_s16(record, 0x0802) + 1;
    product *= bitfield_extract_s16(record, 0x0A02) + 1;
    product *= bitfield_extract_s16(record, 0x0C02) + 1;
    return product;
}

void swap_words(uint32_t first) {
    const uint32_t kept = load<uint32_t>(first);
    store<uint32_t>(first, load<uint32_t>(first + 4));
    store<uint32_t>(first + 4, kept);
}

}  // namespace

// Fills `ids` and `scores` (two 11-word lists each, one per team) with the player indices 11 * team + k and their
// scores - the product of (level + 1) of the player's level record, plus 1000000 for the team code's favoured player -
// then sorts each team's lists by ascending score (a bubble sort of 11 passes that swaps the ids along).
void team_rank_players_by_level(uint32_t ids, uint32_t scores, ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves and restores MACL around its multiplications
    for (int32_t team = 0; team < kTeams; ++team) {
        const uint32_t records =
            load<uint32_t>(kLevelRecordSets + 4 * static_cast<uint32_t>(team_code(context, team)));
        const uint32_t teamIds = ids + kListBytes * static_cast<uint32_t>(team);
        const uint32_t teamScores = scores + kListBytes * static_cast<uint32_t>(team);
        for (int32_t k = 0; k < kTeamSize; ++k) {
            store<uint32_t>(teamIds + 4 * k, static_cast<uint32_t>(kTeamSize * team + k));
            store<uint32_t>(teamScores + 4 * k, level_product(records + kLevelRecordSize * static_cast<uint32_t>(k)));
            const uint32_t favoured = 3 * static_cast<uint32_t>(team_code(context, team));
            if (load<uint8_t>(kFavouredPlayers + favoured) == static_cast<uint32_t>(k)) {
                store<uint32_t>(teamScores + 4 * k, load<uint32_t>(teamScores + 4 * k) + kFavouredBonus);
            }
        }
    }
    for (int32_t team = 0; team < kTeams; ++team) {
        const uint32_t teamIds = ids + kListBytes * static_cast<uint32_t>(team);
        const uint32_t teamScores = scores + kListBytes * static_cast<uint32_t>(team);
        for (int32_t pass = kTeamSize; pass != 0; --pass) {
            for (uint32_t j = 0; j < kTeamSize - 1; ++j) {
                if (load<int32_t>(teamScores + 4 * j) > load<int32_t>(teamScores + 4 * j + 4)) {
                    swap_words(teamScores + 4 * j);
                    swap_words(teamIds + 4 * j);
                }
            }
        }
    }
}

// Walks all 22 players in level order (team_rank_players_by_level). For an active player (s16 +0x44 non-zero):
//  * beyond z = 30 it is put back on the line z = 30 at x = (11 - rank) * 0.7 (negated for the first team), its
//    animation is reset (player_anim_set_0c0da4e0(player, 0, +0x18, 1, 1)) and its heading word +0x2C cleared;
//  * otherwise, once the frame counter at 0C29E19E reaches 300, its heading word steps towards the per-rank target
//    (table 0C13A12C) by the per-rank step (0C13A184), added for the second team and subtracted for the first,
//    unless it is already equal.
void player_update_all(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 204;  // r10..r13, fr15, pr, macl and the two 88-byte lists
    constexpr uint32_t kScoresOffset = 0, kIdsOffset = 88;
    constexpr uint32_t kRankPlayers = 0x0C0C13D8;   // team_rank_players_by_level
    constexpr uint32_t kAnimSet = 0x0C0DA4E0;       // player_anim_set_0c0da4e0(player, value, word, a, b)
    constexpr uint32_t kFrameCounter = 0x0C29E19E;  // u16
    constexpr uint32_t kHeadingTargets = 0x0C13A12C, kHeadingSteps = 0x0C13A184;  // words per rank
    constexpr uint32_t kPlayerActive = 0x44;        // s16
    constexpr uint32_t kPlayerAnimWord = 0x18;
    constexpr uint32_t kPlayerHeading = 0x2C;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr float kLineZ = 30.0f;
    constexpr float kLineSpacing = 0.7f;            // game value 0x3F333333
    constexpr int32_t kStartFrame = 300;

    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t ids = frame[kIdsOffset];
    call_game<void>(kRankPlayers, ids, frame[kScoresOffset]);
    for (int32_t i = 0; i < kTeams * kTeamSize; ++i) {
        const int32_t team = game_div(i, kTeamSize);
        const int32_t rank = game_mod(i, kTeamSize);
        const uint32_t list = ids + kListBytes * static_cast<uint32_t>(team);
        const uint32_t index = load<uint32_t>(list + 4 * static_cast<uint32_t>(rank));
        const uint32_t player = match.player(static_cast<int32_t>(index));
        if (load<int16_t>(player + kPlayerActive) == 0) continue;
        if (load<float>(player + kPlayerZ) > kLineZ) {
            store<float>(player + kPlayerZ, kLineZ);
            const float offset = static_cast<float>(kTeamSize - rank) * kLineSpacing;
            store<float>(player + kPlayerX, i >= kTeamSize ? offset : -offset);
            call_game<void>(kAnimSet, player, 0, load<uint32_t>(player + kPlayerAnimWord), 1.0f, 1.0f);
            store<uint32_t>(player + kPlayerHeading, 0);
            continue;
        }
        if (static_cast<int32_t>(load<uint16_t>(kFrameCounter)) < kStartFrame) continue;
        const uint32_t slot = 4 * static_cast<uint32_t>(i);
        if (load<uint32_t>(player + kPlayerHeading) == load<uint32_t>(kHeadingTargets + slot)) continue;
        const uint32_t heading = load<uint32_t>(player + kPlayerHeading);
        const uint32_t step = load<uint32_t>(kHeadingSteps + slot);
        store<uint32_t>(player + kPlayerHeading, (i >= kTeamSize ? heading + step : heading - step) & 0xFFFF);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C13D8, team_rank_players_by_level, game::player::team_rank_players_by_level)
VS2_GAME_FUNCTION(0x0C0C1B90, player_update_all, game::player::player_update_all)
