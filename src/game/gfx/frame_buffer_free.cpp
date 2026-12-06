// Releasing the two frame buffers: kmiFBfreeEx (Katana SDK) frees a pair of frame-buffer regions in texture
// memory, and the graphics library's wrapper frees the pair it allocated and, when that worked, clears the lists'
// used-word counts.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kFbFreeMark = 0x0C057100;   // tex_fb_free_mark(buffer): marks the region free, returns its block
constexpr uint32_t kFreeBlock = 0x0C0552FA;    // tex_free_block(block): 0, or an error code
constexpr uint32_t kFreeFrameBuffers = 0x0C050392;   // gfx_kmi_fb_free_if_set (below)
constexpr uint32_t kKmiFbFreeEx = 0x0C0553C0;        // kmiFBfreeEx (below)

constexpr uint32_t kFrameBuffers = 0x0C20F3FC;   // the two frame buffers (+0, +4)
constexpr uint32_t kUsedWords = 0x0C20F404;      // words already used in each of the five lists
constexpr uint32_t kListCount = 5;
constexpr uint32_t kListContext = 0x0C1BAF20;    // the global strip context, passed along and not used

}  // namespace

// kmiFBfreeEx: frees the region of `first`; when that returns 0 it stops there and returns 0, any other result
// goes on to free `second` and returns that result. The original keeps both arguments and each block in its
// 12-byte frame (pr, two words).
uint32_t kmiFBfreeEx(uint32_t first, uint32_t second) {
    GuestFrame frame(12);
    store<uint32_t>(frame[0], first);
    store<uint32_t>(frame[4], second);
    uint32_t block = call_game<uint32_t>(kFbFreeMark, first);
    store<uint32_t>(frame[0], block);
    const uint32_t result = call_game<uint32_t>(kFreeBlock, block);
    if (result == 0) return 0;
    block = call_game<uint32_t>(kFbFreeMark, load<uint32_t>(frame[4]));
    store<uint32_t>(frame[0], block);
    return call_game<uint32_t>(kFreeBlock, block);
}

// gfx_kmi_fb_free_if_set: frees the library's two frame buffers; a non-zero result is returned as is, otherwise the
// five used-word counts are cleared and 0 returned. Its argument is not used.
uint32_t gfx_free_frame_buffers() {
    uint32_t result;
    {
        GuestFrame frame(4);   // pr
        result = call_game<uint32_t>(kKmiFbFreeEx, load<uint32_t>(kFrameBuffers), load<uint32_t>(kFrameBuffers + 4));
    }
    if (result != 0) return result;
    for (uint32_t i = 0; i < kListCount; ++i) {
        loop_back_edge(0x0C0503B8);
        store<uint32_t>(kUsedWords + 4 * i, 0u);
    }
    return 0;
}

// gfx_forward_global_strip_context_to_submit: a tail jump to gfx_kmi_fb_free_if_set with r4 = 0C1BAF20.
uint32_t gfx_forward_global_strip_context_to_submit() {
    return tail_call_game<uint32_t>(kFreeFrameBuffers, kListContext);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0553C0, kmiFBfreeEx, game::gfx::kmiFBfreeEx)
VS2_GAME_FUNCTION(0x0C050392, gfx_kmi_fb_free_if_set, game::gfx::gfx_free_frame_buffers)
VS2_GAME_FUNCTION(0x0C026C00, gfx_forward_global_strip_context_to_submit, game::gfx::gfx_forward_global_strip_context_to_submit)
