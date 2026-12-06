// The partial refresh of a team record (team_refresh_changes): each player of the team has its speed rows chosen
// again for the parts of the team settings that changed and concern its role.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {

// match_select_speed_rows @0C0FEA78 (team, changed): for every player of the team (indices +4 .. +44), the mask of the
// changed parts that apply to it: bit 2 always (when changed); bit 8 when the role byte list at +130..+132 names the
// player's role (s8 +17 of its team record) and the first such entry's words +572 / +560 differ; bit 16 the same for
// the list at +134..+136 with the words +608 / +588 on; bit 32 when the bytes +138 or +140 name the role. A non-empty
// mask goes to player_choose_speed_rows with the player's team record.
void select_speed_rows(uint32_t team, uint32_t changed, ContextPointer context) {
    constexpr uint32_t kChooseSpeedRows = 0x0C0CA826;   // player_choose_speed_rows(team record, mask)
    constexpr uint32_t kContextPlayers = 196, kPlayerTeamRecord = 3328, kRecordRole = 17;
    constexpr uint32_t kTeamFirstPlayer = 4, kTeamLastPlayer = 44;
    constexpr uint32_t kRolesA = 130, kRolesAEnd = 133, kWordsA = 572, kPreviousA = 560;
    constexpr uint32_t kRolesB = 134, kRolesBEnd = 137, kWordsB = 604, kPreviousB = 584;
    constexpr uint32_t kRoleC = 138, kRoleD = 140;
    constexpr uint32_t kAlways = 2, kPartA = 8, kPartB = 16, kPartC = 32;
    constexpr int8_t kNoRole = -2;
    GuestFrame frame(36);   // saved r8..r13, pr and two locals

    // Whether the first entry of the role list [`list`, `end`) naming `role` has differing words; the word offset
    // starts at `offset` and advances by 4 per entry. The loops are entered at their test, so the safe point comes
    // before every pass.
    const auto role_part_changed = [&](uint32_t list, uint32_t end, uint32_t offset, uint32_t words,
                                       uint32_t previous, int8_t role, uint32_t loopHead) {
        for (uint32_t cursor = team + list;;) {
            if (cursor >= team + end) return false;
            loop_back_edge(loopHead);
            const int8_t entry = load<int8_t>(cursor);
            ++cursor;
            if (entry != kNoRole && entry == role) {
                return load<uint32_t>(team + words + offset) != load<uint32_t>(team + previous + offset);
            }
            offset += 4;
        }
    };

    for (int32_t index = load<int32_t>(team + kTeamFirstPlayer);;) {
        if (index > load<int32_t>(team + kTeamLastPlayer)) break;
        loop_back_edge(0x0C0FEA9C);
        const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * static_cast<uint32_t>(index));
        const uint32_t record = load<uint32_t>(player + kPlayerTeamRecord);
        const int8_t role = load<int8_t>(record + kRecordRole);
        uint32_t mask = (changed & kAlways) != 0 ? kAlways : 0;
        if ((changed & kPartA) != 0 &&
            role_part_changed(kRolesA, kRolesAEnd, 0, kWordsA, kPreviousA, role, 0x0C0FEACA)) {
            mask |= kPartA;
        }
        if ((changed & kPartB) != 0 &&
            role_part_changed(kRolesB, kRolesBEnd, 4, kWordsB, kPreviousB, role, 0x0C0FEB16)) {
            mask |= kPartB;
        }
        if ((changed & kPartC) != 0 && (load<int8_t>(team + kRoleC) == role || load<int8_t>(team + kRoleD) == role)) {
            mask |= kPartC;
        }
        // (The original then compares the bytes +141 and +145 with the role and drops the result.)
        if (mask != 0) call_game(kChooseSpeedRows, record, mask);
        ++index;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FEA78, match_select_speed_rows, game::player::select_speed_rows)
