// Whether the final of a competition record has a team in either of its cells.
#include <cstdint>

#include "abi.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::competition {

// competition_slot_is_unassigned(record): 1 when one of the final's two cells (+68, +70; mark bytes, -2 empty, 112
// a placeholder team) holds a team, 0 when both are empty or placeholders.
int32_t final_has_team(uint32_t record) {
    constexpr int8_t kEmpty = -2, kPlaceholder = 112;
    const auto open = [](int8_t mark) { return mark == kEmpty || mark == kPlaceholder; };
    const Knockout& bracket = in_game_memory<Knockout>(record);
    if (!open(bracket.final[0].mark)) return 1;
    return open(bracket.final[1].mark) ? 0 : 1;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C087FC4, competition_final_has_team, game::competition::final_has_team)
