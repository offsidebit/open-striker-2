// Loops over the players of one team. A team record keeps the range of its
// players in the controller's player table: the first index at +4 and the
// last at +44 (inclusive); each player's own team-side record is at +0xD00.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kFirstPlayer = 4, kLastPlayer = 44;
constexpr uint32_t kPlayerTeamRecord = 0xD00;

// Calls `function` with the team-side record of every player of `team`.
void for_each_player(ContextPointer context, uint32_t team, uint32_t function) {
    for (int32_t index = load<int32_t>(team + kFirstPlayer); !(index > load<int32_t>(team + kLastPlayer)); ++index) {
        const uint32_t player = MatchContext(context).player(static_cast<uint32_t>(index));
        call_game(function, load<uint32_t>(player + kPlayerTeamRecord));
    }
}

}  // namespace

// team_build_status_lines: builds every player's status line (ai_apply_level_table).
void build_status_lines(ContextPointer context, uint32_t team) {
    constexpr uint32_t kBuildStatus = 0x0C0E5516;      // ai_apply_level_table(record)
    GuestFrame frame(16);    // r13, r12, r11 and pr
    for_each_player(context, team, kBuildStatus);
}

// team_clear_pending_roles: clears every player's pending role (player_clear_pending_role), then the
// team's byte +124.
void clear_pending_roles(ContextPointer context, uint32_t team) {
    constexpr uint32_t kClearRole = 0x0C0E5358;        // player_clear_pending_role(record)
    constexpr uint32_t kPendingFlag = 124;
    GuestFrame frame(16);    // r13, r12, r11 and pr
    for_each_player(context, team, kClearRole);
    store<uint8_t>(team + kPendingFlag, 0);
}

// team_update_player_float_pairs: for every player of both teams, fills the float pair at
// +0x470/+0x478 of the player record. A player whose team-side record has the
// byte +15 equal to 1 gets the pair computed by player_slot_mean_extent (half the sum of
// two floats of its team, truncated) and player_count_offset (from its s8 at +12) -
// unless it belongs to the team named by the u8 at +8 of `request` and its s8
// at +12 equals that team's word +792; every other player copies the pair
// from +0x1D0/+0x1D4 of its team-side record. The meaning of the pair is not
// established.
void update_player_float_pairs(ContextPointer context, uint32_t request) {
    constexpr uint32_t kComputeFirst = 0x0C0E50E2;     // player_slot_mean_extent(player) -> float
    constexpr uint32_t kComputeSecond = 0x0C0E5108;    // player_count_offset(player) -> float
    constexpr uint32_t kRequestTeam = 8;               // u8 in `request`
    constexpr uint32_t kTeamWord792 = 792;             // s32 in the team record
    constexpr uint32_t kPlayerByte12 = 12, kPlayerTeam = 14;    // s8 in the player record
    constexpr uint32_t kFirst = 0x470, kSecond = 0x478;          // floats in the player record
    constexpr uint32_t kSideFlag = 15;                           // s8 in the team-side record
    constexpr uint32_t kSideFirst = 0x1D0, kSideSecond = 0x1D4;  // floats in the team-side record
    constexpr int8_t kComputed = 1;
    constexpr uint32_t kTeams = 2;
    GuestFrame frame(32);    // r8..r13, pr and the saved `request`
    const MatchContext match(context);
    for (uint32_t side = 0; side < kTeams; ++side) {
        const uint32_t team = match.team(side);
        for (int32_t index = load<int32_t>(team + kFirstPlayer); !(index > load<int32_t>(team + kLastPlayer));
             ++index) {
            const uint32_t player = match.player(static_cast<uint32_t>(index));
            const uint32_t side_record = load<uint32_t>(player + kPlayerTeamRecord);
            bool compute = false;
            if (load<int8_t>(side_record + kSideFlag) == kComputed) {
                // The request's byte is zero-extended, the player's sign-extended.
                const int32_t request_team = load<uint8_t>(request + kRequestTeam);
                compute = request_team != load<int8_t>(player + kPlayerTeam) ||
                          load<int32_t>(team + kTeamWord792) != load<int8_t>(player + kPlayerByte12);
            }
            if (compute) {
                store<float>(player + kFirst, call_game<float>(kComputeFirst, player));
                store<float>(player + kSecond, call_game<float>(kComputeSecond, player));
            } else {
                // Copied as raw words: the original moves them with fmov.s, which keeps every bit.
                store<uint32_t>(player + kSecond, load<uint32_t>(side_record + kSideSecond));
                store<uint32_t>(player + kFirst, load<uint32_t>(side_record + kSideFirst));
            }
        }
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0FEF96, team_build_status_lines, game::match::build_status_lines)
VS2_GAME_FUNCTION(0x0C0FDDF0, team_clear_pending_roles, game::match::clear_pending_roles)
VS2_GAME_FUNCTION(0x0C0F518A, team_update_player_float_pairs, game::match::update_player_float_pairs)
