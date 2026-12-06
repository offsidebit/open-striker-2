// Setting up the tile accelerator lists, the two frame buffers and the built-in texture at start-up.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kListContext = 0x0C1BAF20;      // the global strip context
constexpr uint32_t kFrontBuffer = 0x0C1AC09C, kBackBuffer = 0x0C1AC0C4;   // the two frame-buffer surfaces
constexpr uint32_t kBuiltinLoaded = 0x0C1AC118;

constexpr uint32_t kListSetupFull = 0x0C04FCEE;    // gfx_ta_list_setup_full(context, a, b, c, [d])
constexpr uint32_t kAllocFrameBuffer = 0x0C04A960; // ta_alloc_frame_buffer(surface, 0, 0, 0, [0])
constexpr uint32_t kBindRenderTargets = 0x0C04B8F6;   // ta_bind_render_targets(first, second, height, word)
constexpr uint32_t kLoadBuiltinTexture = 0x0C0255B0;  // tex_load_builtin()

}  // namespace

// gfx_init_frame_buffers_and_builtin_texture: sets up the lists with the four arguments (the fourth passed on the
// stack), creates the two frame buffers, binds them as render targets and loads the built-in texture once.
// Returns 1. The original keeps its arguments in a 16-byte frame below pr (it also reads the display mode at
// 0C1AC090, and does nothing with it).
uint32_t gfx_init_frame_buffers_and_builtin_texture(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    {
        GuestFrame frame(20);
        store<uint32_t>(frame[4], a);
        store<uint32_t>(frame[8], b);
        store<uint32_t>(frame[0], c);
        store<uint32_t>(frame[12], d);
        {
            PushedWords fifth({d});
            call_game(kListSetupFull, kListContext, a, b, c);
            {
                PushedWords zero({0u});
                call_game(kAllocFrameBuffer, kFrontBuffer, 0u, 0u, 0u);
                PushedWords zeroAgain({0u});
                call_game(kAllocFrameBuffer, kBackBuffer, 0u, 0u, 0u);
            }
        }
        call_game(kBindRenderTargets, kFrontBuffer, kBackBuffer, 0u, 1u);
        if (load<uint32_t>(kBuiltinLoaded) == 0) {
            call_game(kLoadBuiltinTexture);
            store<uint32_t>(kBuiltinLoaded, 1u);
        }
    }
    return 1;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025CA0, gfx_init_frame_buffers_and_builtin_texture, game::gfx::gfx_init_frame_buffers_and_builtin_texture)
