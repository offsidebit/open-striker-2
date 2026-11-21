// Per-frame follow-up of a team's active player slot: hands the slot to the player the match state names and
// refreshes the team's zone groups when the active player's position code changed.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearStateFlags = 0x0C0F5824;  // player_clear_state_flags(controller record)
constexpr uint32_t kSetActiveSlot = 0x0C0FF79A;    // player_set_active_slot(team, slot)
constexpr uint32_t kCollectZones = 0x0C0FED10;     // team_collect_neighbour_zones(team, player)

constexpr int32_t kNoSlot = -2;

// Team record fields.
constexpr uint32_t kSide = 0;            // s8
constexpr uint32_t kZoneCode = 448;      // word: the position code the zone groups were built for
constexpr uint32_t kActiveSlot = 776;    // word: index of the active player
constexpr uint32_t kFrames = 784;        // word: counted every call

// Player and owner fields.
constexpr uint32_t kPlayerTeamSlot = 12;  // s8
constexpr uint32_t kPlayerOwner = 0xD00;
constexpr uint32_t kOwnerPosition = 17;   // s8: position code
constexpr uint32_t kOwnerActionA = 628, kOwnerActionB = 632;  // pointers to records whose u8 +19 is a kind
constexpr uint32_t kOwnerUsesB = 836;     // u8
constexpr uint8_t kKindKept = 3;

constexpr uint32_t kCtxState = 8, kCtxController = 16;
constexpr uint32_t kStateSlots = 8;          // words per side: the slot the state hands the side's control to
constexpr uint32_t kControllerSlot = 16;     // word of the controller record

uint32_t active_player(ContextPointer context, uint32_t team) {
    return load<uint32_t>(context.address + 0xC4 + 4 * load<uint32_t>(team + kActiveSlot));  // MatchContext::player
}

}  // namespace

// Counts the frame (+784). When the match state names another slot for this side (not -2 and not the active one),
// the controller record is reset first - if the active player belongs to the controller's slot and neither of its
// owner's action records (+628, or +632 when +836 is 1) has kind 3 - and the slot is handed over. Then, when the
// active player's position code differs from the one the zone groups were built for, they are rebuilt (a tail jump).
void team_follow_active_slot(uint32_t team, ContextPointer context) {
    const MatchContext ctx(context);
    {
        constexpr uint32_t kFrameBytes = 12;  // r12, r13 and pr
        const GuestFrame frame(kFrameBytes);
        const int32_t side = load<int8_t>(team + kSide);
        const uint32_t named = load<uint32_t>(ctx.state() + kStateSlots + 4 * static_cast<uint32_t>(side));
        store<uint32_t>(team + kFrames, load<uint32_t>(team + kFrames) + 1);
        if (static_cast<int32_t>(named) != kNoSlot && named != load<uint32_t>(team + kActiveSlot)) {
            const uint32_t player = active_player(context, team);
            const uint32_t controllerSlot =
                load<uint32_t>(load<uint32_t>(context.address + kCtxController) + kControllerSlot);
            const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
            if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot))) == controllerSlot) {
                const bool keptA = load<uint8_t>(load<uint32_t>(owner + kOwnerActionA) + 19) == kKindKept;
                if (!keptA) {
                    const bool keptB = load<uint8_t>(owner + kOwnerUsesB) == 1 &&
                                       load<uint8_t>(load<uint32_t>(owner + kOwnerActionB) + 19) == kKindKept;
                    if (!keptB) call_game<void>(kClearStateFlags, load<uint32_t>(context.address + kCtxController));
                }
            }
            call_game<void>(kSetActiveSlot, team, named);
        }
    }
    const int32_t position = load<int8_t>(load<uint32_t>(active_player(context, team) + kPlayerOwner) + kOwnerPosition);
    if (static_cast<int32_t>(load<uint32_t>(team + kZoneCode)) == position) return;
    tail_call_game<void>(kCollectZones, team, active_player(context, team));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FF6E6, team_follow_active_slot, game::player::team_follow_active_slot)
