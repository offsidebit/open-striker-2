// Small PVR wrappers of the Kamui library: the tile accelerator / core soft reset pulse, and the store-queue copy
// out of video memory.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPvrWriteReg = 0x0C058AC4;   // pvr_write_reg(register offset, value) -> 1
constexpr uint32_t kCopyWords = 0x0C058A3E;     // sq_copy_words(destination, source, bytes)

}  // namespace

// Pulses SOFTRESET (PVR register 8): sets the TA and core reset bits (3), writes 0 to register 0 (the read-only ID
// register; the write only spends a bus cycle while the reset is held) and releases the reset. Returns the last
// register write's result.
int32_t pvr_soft_reset_ta_core() {
    constexpr uint32_t kSoftResetRegister = 8, kIdRegister = 0;
    constexpr uint32_t kResetTaAndCore = 3;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr
    GuestFrame frame(kFrameBytes);
    call_game(kPvrWriteReg, kSoftResetRegister, kResetTaAndCore);
    call_game(kPvrWriteReg, kIdRegister, 0u);
    return call_game<int32_t>(kPvrWriteReg, kSoftResetRegister, 0u);
}

// Copies `bytes` from video memory at `videoOffset` (through the uncached 32-bit area 0xA5000000) to `destination`
// with the store queues. Returns 1.
int32_t pvr_copy_from_video_memory(uint32_t destination, uint32_t videoOffset, uint32_t bytes) {
    constexpr uint32_t kVideoMemory = 0xA5000000;
    constexpr uint32_t kFrameBytes = 8;   // pr and the spilled offset
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], videoOffset);   // stored by the library and never read back
    call_game(kCopyWords, destination, videoOffset + kVideoMemory, bytes);
    return 1;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C057160, pvr_soft_reset_ta_core, game::gfx::pvr_soft_reset_ta_core)
VS2_GAME_FUNCTION(0x0C058B12, pvr_copy_from_video_memory, game::gfx::pvr_copy_from_video_memory)
