// Selected-slot bookkeeping of the player teams: the controller role counters, the active slot switch and the
// "target list" insertion.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInsertUnique = 0x0C10256C;     // player_list_insert_unique(team, player)
constexpr uint32_t kQueue2Push = 0x0C104CD0;       // player_event_queue2_push(player, code)
constexpr uint32_t kCopyRoleState = 0x0C0E70CE;    // copies a team's role state words (record, record)
constexpr uint32_t kRoleTable = 0x0C192EC8;        // 44-byte rows, one per controller kind
constexpr uint32_t kRoleRowSize = 44;
constexpr uint32_t kCtxRoleMask = 0x3C;            // word: bit mask of the active roles
constexpr uint32_t kCtxControllers = 0x5C;         // inline array of controller record pointers
constexpr uint32_t kTeamFlagA = 21, kTeamFlagB = 23;  // bytes in a team record
constexpr uint32_t kNone = 0xFFFFFFFE;

}  // namespace

// Role counter (+44, best in +40) of a controller record: it counts up while the controller's role mask bits hold
// for the record's current mode (+32: 4, 2 or 3), and resets to 0 otherwise.
void player_update_role_mask_counter(uint32_t record, ContextPointer context) {
    constexpr uint32_t kController = 12, kMode = 32, kBest = 40, kCount = 44, kFlag = 104;
    constexpr uint32_t kRowMaskA = 16, kRowMaskB = 8, kRowMaskC = 12;
    const uint32_t mask = context_word(context, kCtxRoleMask);
    const uint32_t controller = load<uint32_t>(context.address + kCtxControllers +
                                               4 * static_cast<uint32_t>(load<int8_t>(record + kController)));
    const uint32_t row = kRoleTable + kRoleRowSize * load<uint32_t>(controller);
    const uint32_t mode = load<uint32_t>(record + kMode);
    bool counting;
    if ((mask & load<uint32_t>(row + kRowMaskA)) != 0 && mode == 4) {
        counting = true;
    } else {
        const bool pairHeld = (mask & load<uint32_t>(row + kRowMaskB)) != 0 ||
                              ((mask & load<uint32_t>(row + kRowMaskC)) != 0 && load<int8_t>(record + kFlag) == 1);
        counting = (pairHeld && mode == 2) || ((mask & load<uint32_t>(row + kRowMaskC)) != 0 && mode == 3);
    }
    store<uint32_t>(record + kCount, counting ? load<uint32_t>(record + kCount) + 1 : 0);
    if (static_cast<int32_t>(load<uint32_t>(record + kBest)) < static_cast<int32_t>(load<uint32_t>(record + kCount))) {
        store<uint32_t>(record + kBest, load<uint32_t>(record + kCount));
    }
}

// Inserts `player` in its team's target list and queues event 9 for it.
void player_enqueue_event9(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamByte = 14;  // s8 in a player record
    constexpr uint32_t kEventCode = 9;
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    const MatchContext ctx(context);
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = ctx.team(load<int8_t>(ctx.player(static_cast<int32_t>(player)) + kTeamByte));
        call_game<void>(kInsertUnique, team, player, context);
    }
    tail_call_game<void>(kQueue2Push, player, kEventCode, context);
}

// Makes `slot` the active slot of a controller record when it lies within the record's range [+4, +44]: the old
// team flags are updated, the previous slot kept (+780), and the role state is copied from the old team to the new.
void player_set_active_slot(uint32_t record, int32_t slot, ContextPointer context) {
    constexpr uint32_t kLow = 4, kHigh = 44;
    constexpr uint32_t kActive = 776, kPrevious = 780, kPending = 784, kMarker = 448, kModeWord = 120;
    constexpr uint32_t kTeamPointerOffset = Player::kTeamPointer;
    constexpr uint32_t kTeamCounter = 8;  // word in a team record
    const MatchContext ctx(context);
    if (static_cast<int32_t>(load<uint32_t>(record + kLow)) > slot) return;
    if (slot > static_cast<int32_t>(load<uint32_t>(record + kHigh))) return;
    const uint32_t oldTeam =
        load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(record + kActive))) + kTeamPointerOffset);
    store<uint8_t>(oldTeam + kTeamFlagA, 1);
    store<uint8_t>(oldTeam + kTeamFlagB, load<uint32_t>(oldTeam + kTeamCounter) == 0 ? 3 : 0);
    store<uint32_t>(record + kPending, 0);
    store<uint32_t>(record + kPrevious, load<uint32_t>(record + kActive));
    store<uint32_t>(record + kActive, static_cast<uint32_t>(slot));
    store<uint32_t>(record + kMarker, kNone);
    const uint32_t newTeam =
        load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(record + kActive))) + kTeamPointerOffset);
    store<uint8_t>(newTeam + kTeamFlagA, 0);
    store<uint8_t>(newTeam + kTeamFlagB, load<uint32_t>(record + kModeWord) == 1 ? 2 : 1);
    tail_call_game<void>(kCopyRoleState, oldTeam, newTeam);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E70FE, player_update_role_mask_counter, game::player::player_update_role_mask_counter)
VS2_GAME_FUNCTION(0x0C105C8E, player_enqueue_event9, game::player::player_enqueue_event9)
VS2_GAME_FUNCTION(0x0C0FF79A, player_set_active_slot, game::player::player_set_active_slot)
