// The blend and colour-mask state a ring object model is drawn with.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// hud_set_blend_and_mask_flush: for the model record the context keeps at +36, sets the blend pair to the record's
// floats at +116 and +132, each less the one at +80 and then less the global offset at 0C2E1F98, sets the colour mask
// to the record's word at +144 and flushes the dirty render state (a tail call).
void set_model_blend_and_mask(ContextPointer context) {
    constexpr uint32_t kGlobalOffset = 0x0C2E1F98;    // float
    constexpr uint32_t kSetBlendPair = 0x0C114A1C;    // gfx_set_blend_pair_clamped(first, second)
    constexpr uint32_t kSetColorMask = 0x0C114BB2;    // gfx_set_color_mask3(mask)
    constexpr uint32_t kFlushState = 0x0C114502;      // gfx_flush_dirty_state()
    {
        GuestFrame frame(16);   // saved r13, fr15, fr14 and pr
        const uint32_t model = load<uint32_t>(context.address + 36);
        const float offset = load<float>(kGlobalOffset);
        const float base = load<float>(model + 80);
        const float second = (load<float>(model + 132) - base) - offset;
        const float first = (load<float>(model + 116) - base) - offset;
        call_game(kSetBlendPair, first, second);
        call_game(kSetColorMask, load<uint32_t>(load<uint32_t>(context.address + 36) + 144));
    }
    tail_call_game(kFlushState);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C834, hud_set_blend_and_mask_flush, game::hud::set_model_blend_and_mask)
