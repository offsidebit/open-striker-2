// Setting up a matrix stack in a caller-provided buffer (the stack operations themselves are in matrix.cpp).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// Initialises the matrix stack descriptor `stack` over `buffer` with room for `capacity` matrices: the buffer is
// rounded up to 32 bytes (losing one entry when that moved it), the capacity is capped at 32767, the depth is 0
// and the top and base both point at the aligned buffer. The stack is cleared and the current matrix stored as
// its first entry. Returns the aligned base.
uint32_t gfx_alloc_surface(uint32_t stack, uint32_t buffer, int32_t capacity) {
    constexpr uint32_t kAlignment = 32;
    constexpr int32_t kMaxCapacity = 32767;
    constexpr uint32_t kClearStack = 0x0C029F80;
    constexpr uint32_t kStoreMatrix = 0x0C028900;   // gfx_mtx_store_current(destination)
    constexpr uint32_t kFrameBytes = 8;             // saved r14 and pr
    const uint32_t base = (buffer + (kAlignment - 1)) & ~(kAlignment - 1);
    if (buffer != base) capacity -= 1;
    if (capacity > kMaxCapacity) capacity = kMaxCapacity;
    const MatrixStackRecord record(stack);
    record.set_capacity(static_cast<uint16_t>(capacity));
    record.set_depth(0);
    record.set_top(base);
    record.set_base(base);
    GuestFrame frame(kFrameBytes);
    call_game(kClearStack);
    call_game(kStoreMatrix, record.top());
    return record.base();
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C028B10, gfx_alloc_surface, game::gfx::gfx_alloc_surface)
