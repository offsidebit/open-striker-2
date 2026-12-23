// The per-frame step of a player object.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {

// player_step_frame(player): advances the state counters, remembers the position (+0..+8) as the previous one
// (+12..+20), runs the state handler and finally points the view at the player (gfx_camera_look_at_obj_save, a tail
// call: identity, look from the player toward its +24 point, saved as the view pair).
void step_frame(uint32_t player) {
    constexpr uint32_t kPosition = 0, kPreviousPosition = 12;
    {
        GuestFrame frame(8);    // saved r13 and pr
        call::ai_advance_state_counters(player);
        for (uint32_t i = 0; i < 3; ++i)
            store<float>(player + kPreviousPosition + 4 * i, load<float>(player + kPosition + 4 * i));
        call::player_dispatch_state(player);
    }
    call::gfx_camera_look_at_obj_save.tail(player);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C077230, player_step_frame, game::player::step_frame)
