// The default view set-up the graphics state initialisation ends with: model matrix, field of view, depth range
// and aspect, and the neutral colour, blend and offset settings.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kViewState = 0x0C361F3C;            // render state: +56 near, +60 far, +64 aspect
constexpr uint32_t kNear = 56, kFar = 60, kAspect = 64;
constexpr float kDefaultNear = 0x1.0624dcp-9f;          // 0.002 (0x3B03126E)
constexpr float kDefaultFar = 5000000.0f;
constexpr float kDefaultAspect = 0x1.555554p+0f;        // 4/3 rounded down (0x3FAAAAAA)
constexpr uint32_t kDefaultFov = 6144;                  // 1/65536 turns (about 33.75 degrees)

constexpr uint32_t kResetModelMatrix = 0x0C11433E;     // gfx_reset_model_matrix()
constexpr uint32_t kSetFov = 0x0C11476A;               // camera_set_fov(fov)
constexpr uint32_t kSetBlendPair = 0x0C114A1C;         // gfx_set_blend_pair_clamped(a, b)
constexpr uint32_t kSetOffset = 0x0C114C2C;            // gfx_set_offset_vec3(x, y, z)
constexpr uint32_t kSetAltColour = 0x0C114B22;         // gfx_set_color_alt_rgb01(r, g, b)
constexpr uint32_t kSetColour = 0x0C114A92;            // gfx_set_color_rgb01(r, g, b)
constexpr uint32_t kSetStateColour = 0x0C114CF6;       // gfx_set_state_colour(r, g, b)
constexpr uint32_t kSetScalePair = 0x0C114E4E;         // gfx_set_scale_pair(a, b)

}  // namespace

void gfx_set_offset_and_fov() {
    {
        const GuestFrame frame(12);   // saved fr15, fr14 and pr
        store<uint32_t>(frame[8], g_cpu.fr.u[15]);
        store<uint32_t>(frame[4], g_cpu.fr.u[14]);
        store<uint32_t>(frame[0], g_cpu.pr);
        call_game(kResetModelMatrix);
        call_game(kSetFov, kDefaultFov);
        store<float>(kViewState + kNear, kDefaultNear);
        store<float>(kViewState + kFar, kDefaultFar);
        store<float>(kViewState + kAspect, kDefaultAspect);
        call_game(kSetBlendPair, 1.0f, 0.0f);
        call_game(kSetOffset, 1.0f, -2.0f, 1.0f);
        call_game(kSetAltColour, 0.0f, 0.0f, 0.0f);
        call_game(kSetColour, 0.5f, 0.5f, 0.5f);
        call_game(kSetStateColour, 0.0f, 0.0f, 0.0f);
    }
    tail_call_game(kSetScalePair, 0.0f, 0.0f);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C11446C, gfx_set_offset_and_fov, game::gfx::gfx_set_offset_and_fov)
