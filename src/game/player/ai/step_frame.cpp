// The per-frame step of the camera.
#include "abi.h"
#include "camera/camera_record.h"
#include "gfx/functions.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {

// player_step_frame(camera): advances the state counters, remembers the eye as the previous one, runs the state handler
// and finally sets the view from the camera (gfx_camera_look_at_obj_save, a tail call: identity, look from the eye
// toward lookAt, saved as the view pair).
void step_frame(camera::CameraRecord& cam) {
    call::ai_advance_state_counters(cam);
    cam.previousEye = cam.eye;
    call::player_dispatch_state(cam);
    call::gfx_camera_look_at_obj_save.tail(address_of(cam));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C077230, player_step_frame, game::player::step_frame)
