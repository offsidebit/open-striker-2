// The per-frame team AI entry point: resets the team's selection and runs the handler of the current match mode.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kResetSelection = 0x0C1028D8;  // match_reset_team_selection_first_queue(selection)

// The handlers of the match modes 0..3 (the match state's first word), each taking the team's side.
constexpr uint32_t kModeHandlers[] = {
    0x0C102E50,  // 0: the full team AI frame (targets, codes, marks, support chains)
    0x0C102C4E,  // 1
    0x0C102C98,  // 2
    0x0C102C64,  // 3
};

}  // namespace

// Resets the team selection `selection` (clears the first event queue, rolls the player flags, sets the picks to -2),
// then hands `side` to the handler of the current match mode; other modes do nothing more.
void player_dispatch_by_mode(uint32_t selection, uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    const MatchContext ctx(context);
    {
        const GuestFrame frame(kFrameBytes);
        call_game<void>(kResetSelection, selection);
    }
    const uint32_t mode = load<uint32_t>(ctx.state());
    if (mode < sizeof kModeHandlers / sizeof kModeHandlers[0]) tail_call_game<void>(kModeHandlers[mode], side);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C102C08, player_dispatch_by_mode, game::player::player_dispatch_by_mode)
