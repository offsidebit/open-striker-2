// The default view set-up the graphics state initialisation ends with: model matrix, field of view, depth range
// and aspect, and the neutral colour, blend and offset settings.
#include "abi.h"
#include "camera/functions.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kViewState = 0x0C361F3C;            // render state: +56 near, +60 far, +64 aspect
constexpr uint32_t kNear = 56, kFar = 60, kAspect = 64;
constexpr float kDefaultNear = 0x1.0624dcp-9f;          // 0.002 (0x3B03126E)
constexpr float kDefaultFar = 5000000.0f;
constexpr float kDefaultAspect = 0x1.555554p+0f;        // 4/3 rounded down (0x3FAAAAAA)
constexpr uint32_t kDefaultFov = 6144;                  // 1/65536 turns (about 33.75 degrees)

}  // namespace

void gfx_set_offset_and_fov() {
    {
        const GuestFrame frame(12);   // saved fr15, fr14 and pr
        store<uint32_t>(frame[8], g_cpu.fr.u[15]);
        store<uint32_t>(frame[4], g_cpu.fr.u[14]);
        store<uint32_t>(frame[0], g_cpu.pr);
        call::gfx_reset_model_matrix();
        call::camera_set_fov(kDefaultFov);
        store<float>(kViewState + kNear, kDefaultNear);
        store<float>(kViewState + kFar, kDefaultFar);
        store<float>(kViewState + kAspect, kDefaultAspect);
        call::gfx_set_blend_pair_clamped(1.0f, 0.0f);
        call::gfx_set_offset_vec3(1.0f, -2.0f, 1.0f);
        call::gfx_set_color_alt_rgb01(0.0f, 0.0f, 0.0f);
        call::gfx_set_color_rgb01(0.5f, 0.5f, 0.5f);
        call::gfx_set_state_colour(0.0f, 0.0f, 0.0f);
    }
    call::gfx_set_scale_pair.tail(0.0f, 0.0f);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C11446C, gfx_set_offset_and_fov, game::gfx::gfx_set_offset_and_fov)
