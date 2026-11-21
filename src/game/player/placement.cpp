// Placement of a player: sets the animation, then initialises the player from its entity.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAnimSetFunction = 0x0C0DA4E0;    // player_anim_set_0c0da4e0(entity, a, b)
constexpr uint32_t kInitFromEntityFunction = 0x0C06B43E;  // player_init_from_entity(player, entity)
}  // namespace

// `first` is the player record (used by the tail call), `entity` the entity record; the last two values go to the
// animation setter, the last one also in the fourth argument position it left untouched.
void place_player(uint32_t first, uint32_t entity, uint32_t animA, uint32_t animB) {
    {
        GuestFrame frame(20);  // return address and four argument spill words (kept: callees may read the stack)
        store<uint32_t>(frame[4], first);
        store<uint32_t>(frame[0], entity);
        store<uint32_t>(frame[8], animA);
        store<uint32_t>(frame[12], animB);
        call_game<void>(kAnimSetFunction, entity, animA, animB, animB);
    }
    tail_call_game<void>(kInitFromEntityFunction, first, entity);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06B488, player_place_from_entity, game::player::place_player)
