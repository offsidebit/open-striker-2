// The team's choice of who is on the ball.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlayerTable = 0xC4;                  // controller: player record pointers

uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayerTable + 4 * index);
}

}  // namespace

// team_update_ball_owner: for team player `player`, records at +0xC0 whether its team
// (byte +0) differs from the +8 record's team (+0x2C), then makes the
// member at +0x318 (when its team is the one of the +0x18 record) or the
// member nearest that record's point the active slot (tail call).
void update_ball_owner(ContextPointer context, uint32_t player) {
    constexpr uint32_t kFindNearestMember = 0x0C0E1AA0;    // team_find_nearest_member(team, mode, x, z)
    constexpr uint32_t kSetActiveSlot = 0x0C0FF79A;        // player_set_active_slot(player, slot)
    constexpr uint32_t kOtherTeam = 0xC0, kOwnerIndex = 0x318;
    constexpr uint32_t kMemberSlot = 0x0C;                 // s8 of a player record
    int32_t slot;
    {
        // Saved r12, r13, pr and a local.
        GuestFrame frame(16);
        const uint32_t record8 = load<uint32_t>(context.address + 8);
        store<uint8_t>(player + kOtherTeam, load<int8_t>(player) == load<int32_t>(record8 + 0x2C) ? 0 : 1);
        const uint32_t record18 = load<uint32_t>(context.address + 0x18);
        uint32_t member;
        if (load<uint8_t>(record18 + 8) == load<int8_t>(player)) {
            member = player_at(context, load<uint32_t>(player + kOwnerIndex));
            store<int32_t>(load<uint32_t>(context.address + 8) + 0x50, load<int8_t>(member + kMemberSlot));
        } else {
            store<uint32_t>(frame[0], record18);
            const int32_t index = call_game<int32_t>(kFindNearestMember, static_cast<int32_t>(load<int8_t>(player)), 1,
                                                     load<float>(record18 + 28), load<float>(record18 + 32));
            member = player_at(context, static_cast<uint32_t>(index));
        }
        slot = load<int8_t>(member + kMemberSlot);
    }
    tail_call_game(kSetActiveSlot, player, slot);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0FD91C, team_update_ball_owner, game::match::update_ball_owner)
