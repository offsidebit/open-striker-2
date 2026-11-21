// Flushing a selection of the five tile-accelerator lists of the list bank at 0C1BAF20 through the store queue.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// ta_flush_lists_by_mask: for each set bit i (0..4) of the stack argument `mask`, flushes list i of the bank
// with ta_list_flush_via_sq(bank, i, first, second, [stack] third, fourth).
void ta_flush_lists_by_mask(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kFlushList = 0x0C0516AA;   // ta_list_flush_via_sq
    constexpr uint32_t kListBank = 0x0C1BAF20;
    constexpr uint32_t kLists = 5;
    int32_t mask = stack_argument<int32_t>(0);
    GuestFrame frame(40);   // five saved registers, pr and the copies of the four register arguments
    for (uint32_t list = 0; list < kLists; ++list, mask >>= 1) {
        if ((mask & 1) == 0) continue;
        PushedWords stackArguments{fourth, third};
        call_game(kFlushList, kListBank, list, first, second);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0260D0, ta_flush_lists_by_mask, game::gfx::ta_flush_lists_by_mask)
