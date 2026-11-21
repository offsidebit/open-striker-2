// The graphics library's matrix stack slots. The live matrix stack is described by the 12-byte header at 0C1AD308
// (gfx/matrix.h); the headers of all the stacks are kept in 12-byte slots from that same address, so slot 0 is the
// live header itself, and the byte at 0C1AD304 says which slot is live.
#include "abi.h"
#include "gfx/matrix.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kHeaderSize = 12;

uint32_t stack_slot(uint32_t slot) { return MatrixStack::kAddress + kHeaderSize * slot; }

}  // namespace

// Sets up the game's matrix stacks: slots 2 and 3 get three matrices each in the library's own buffers, slot 1 gets
// `buffer` with room for `capacity` + 1 matrices; slot 1 is made live and its header copied to the live one.
// Returns slot 1's aligned base.
uint32_t gfx_init_surfaces(uint32_t buffer, int32_t capacity) {
    constexpr uint32_t kAllocStack = 0x0C028B10;    // gfx_alloc_surface(header, buffer, capacity)
    constexpr uint32_t kActiveSlot = 0x0C1AD304;    // s8: the live slot
    constexpr uint32_t kSlot2Buffer = 0x0C1AD338, kSlot3Buffer = 0x0C1AD3F8;
    constexpr int32_t kLibraryCapacity = 3;
    constexpr uint32_t kGameSlot = 1;
    uint32_t base;
    {
        GuestFrame frame(20);   // saved r14, pr and three locals
        call_game(kAllocStack, stack_slot(2), kSlot2Buffer, kLibraryCapacity);
        call_game(kAllocStack, stack_slot(3), kSlot3Buffer, kLibraryCapacity);
        base = call_game<uint32_t>(kAllocStack, stack_slot(kGameSlot), buffer, capacity + 1);
    }
    store<int8_t>(kActiveSlot, static_cast<int8_t>(kGameSlot));
    copy_struct_words(MatrixStack::kAddress, stack_slot(kGameSlot), kHeaderSize);
    return base;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C028B50, gfx_init_surfaces, game::gfx::gfx_init_surfaces)
