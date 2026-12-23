// Placement of a player: sets the animation, then initialises the player from its entity.
#include "abi.h"
#include "guest.h"
#include "player/ai/functions.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {
// `first` is the player record (used by the tail call), `entity` the entity record; the other values go to the
// animation setter.
void place_player(uint32_t first, uint32_t entity, uint32_t anim, uint32_t flags, float animFrame, float rate) {
    {
        GuestFrame frame(20);  // return address and four argument spill words (kept: callees may read the stack)
        store<uint32_t>(frame[4], first);
        store<uint32_t>(frame[0], entity);
        store<uint32_t>(frame[8], anim);
        store<uint32_t>(frame[12], flags);
        call::player_anim_set(entity, static_cast<int32_t>(anim), flags, animFrame, rate);
    }
    call::player_init_from_entity.tail(first, entity);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06B488, player_place_from_entity, game::player::place_player)
