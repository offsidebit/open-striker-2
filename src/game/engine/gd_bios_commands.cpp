// The GD-ROM BIOS layer the disc code reaches through the function table at 0C12A51C: the syscall stubs 6..9 (GD-ROM
// vector 8C0000BC, r6 = 0, r7 = the call), and the command wrappers that put their arguments in a parameter block on
// the stack and queue a drive command through gd_bios_call_0 (syscall 0, "send command"). The command codes and
// syscall numbers are the BIOS's (as the homebrew SDKs number them: 19 table of contents, 20/21 play, 22 pause,
// 23 release, 27 seek, 28 stream read, 34 subcode, 36 status; syscall 6 requests a DMA transfer, 7 checks it,
// 8 aborts a command, 9 resets the drive).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kGdromVector = 0x8C0000BC;     // GD-ROM syscall; r7 selects the call
constexpr uint32_t kSendCommand = 0x0C02FCF0;     // gd_bios_call_0(command, parameter block)
constexpr uint32_t kCacheInvalidate = 0x0C051854; // cpu_cache_invalidate_range(address, bytes), block-aligned
constexpr uint32_t kCachePurge = 0x0C051A82;      // engine_irq_jump_if_nonzero(address, bytes), any alignment

constexpr uint32_t kSegmentShift = 28;
constexpr uint32_t kSegmentMask = 15;
constexpr uint32_t kUncachedSegment = 10;        // 0xA0000000: the uncached mirror
constexpr uint32_t kCacheLineMask = 31;

// The stub every syscall entry is: r6 = 0, r7 = `call`, the caller's r4 and r5, jump through the vector.
uint32_t gd_syscall(uint32_t call, uint32_t a, uint32_t b) {
    return call_game<uint32_t>(load<uint32_t>(kGdromVector), a, b, 0u, call);
}

// A command with a two-word parameter block: frame = saved r14 and pr + the block.
uint32_t send_command_2(uint32_t command, uint32_t first, uint32_t second) {
    GuestFrame frame(16);
    const uint32_t block = frame[0];
    store<uint32_t>(block, first);
    store<uint32_t>(block + 4, second);
    return call_game<uint32_t>(kSendCommand, command, block);
}

// A command with a four-word parameter block: frame = saved r14 and pr + the block.
uint32_t send_command_4(uint32_t command, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    GuestFrame frame(24);
    const uint32_t block = frame[0];
    store<uint32_t>(block, a);
    store<uint32_t>(block + 4, b);
    store<uint32_t>(block + 8, c);
    store<uint32_t>(block + 12, d);
    return call_game<uint32_t>(kSendCommand, command, block);
}

// engine_bios_vector_jump_6..9: GD-ROM syscalls 6..9 with the caller's r4 and r5.
uint32_t gd_call_6(uint32_t a, uint32_t b) { return gd_syscall(6, a, b); }
uint32_t gd_call_7(uint32_t a, uint32_t b) { return gd_syscall(7, a, b); }
uint32_t gd_call_8(uint32_t a, uint32_t b) { return gd_syscall(8, a, b); }
uint32_t gd_call_9(uint32_t a, uint32_t b) { return gd_syscall(9, a, b); }

// engine_bios_vector_jump_8_thunk / _9_thunk: jumps (no frame) to the syscall 8 / 9 stubs.
uint32_t gd_call_8_thunk(uint32_t a, uint32_t b) { return gd_call_8(a, b); }
uint32_t gd_call_9_thunk(uint32_t a, uint32_t b) { return gd_call_9(a, b); }

// engine_bios_vector_7_caller: syscall 7 from a frame holding only the return address.
uint32_t gd_call_7_framed(uint32_t a, uint32_t b) {
    GuestFrame frame(4);
    return gd_call_7(a, b);
}

// engine_cache_invalidate_bios_store(a, address, bytes): syscall 6 with r4 = a and r5 = a block {address, bytes};
// when it returns 0, `bytes` is not 0 and `address` is outside the uncached mirror, the cache is invalidated over
// the destination (purged when the address is not 32-byte aligned). Returns the syscall's result.
uint32_t gd_dma_transfer(uint32_t a, uint32_t address, uint32_t bytes) {
    GuestFrame frame(24);   // saved r14, r13, r12, pr + the 8-byte block
    const uint32_t block = frame[0];
    store<uint32_t>(block, address);
    store<uint32_t>(block + 4, bytes);
    const uint32_t result = gd_call_6(a, block);
    if (result != 0 || bytes == 0) return result;
    const uint32_t segment = static_cast<uint32_t>(static_cast<int32_t>(address) >> kSegmentShift) & kSegmentMask;
    if (segment == kUncachedSegment) return result;
    if ((address & kCacheLineMask) == 0) {
        call_game<void>(kCacheInvalidate, address, bytes);
    } else {
        call_game<void>(kCachePurge, address, bytes);
    }
    return result;
}

// The command wrappers (r4.. = the parameter words; zero words where the original stores r3 = 0).
uint32_t gd_cmd_stream_read(uint32_t a, uint32_t b) { return send_command_2(28, a, b); }
uint32_t gd_cmd_seek(uint32_t a) { return send_command_2(27, a, 0); }
uint32_t gd_cmd_play(uint32_t a, uint32_t b, uint32_t c) { return send_command_4(20, a, b, c, 0); }
uint32_t gd_cmd_play2(uint32_t a, uint32_t b, uint32_t c) { return send_command_4(21, a, b, c, 0); }
uint32_t gd_cmd_release(uint32_t a) { return send_command_2(23, a, 0); }
uint32_t gd_cmd_toc2(uint32_t a, uint32_t b) { return send_command_2(19, a, b); }
uint32_t gd_cmd_subcode(uint32_t a, uint32_t b, uint32_t c) { return send_command_4(34, a, b, c, 0); }
uint32_t gd_cmd_status(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return send_command_4(36, a, b, c, d); }

// engine_gd_bios_call_0_zero_r5: command 22 with no parameter block (r5 = 0), from a frame holding only pr.
uint32_t gd_cmd_pause() {
    GuestFrame frame(4);
    return call_game<uint32_t>(kSendCommand, 22u, 0u);
}

}  // namespace
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02FD68, engine_bios_vector_jump_6, game::engine::gd_call_6)
VS2_GAME_FUNCTION(0x0C02FD7C, engine_bios_vector_jump_7, game::engine::gd_call_7)
VS2_GAME_FUNCTION(0x0C02FD90, engine_bios_vector_jump_8, game::engine::gd_call_8)
VS2_GAME_FUNCTION(0x0C02FDA4, engine_bios_vector_jump_9, game::engine::gd_call_9)
VS2_GAME_FUNCTION(0x0C03009A, gd_cmd_stream_read, game::engine::gd_cmd_stream_read)
VS2_GAME_FUNCTION(0x0C0300B6, gd_dma_transfer, game::engine::gd_dma_transfer)
VS2_GAME_FUNCTION(0x0C0301C8, engine_bios_vector_jump_8_thunk, game::engine::gd_call_8_thunk)
VS2_GAME_FUNCTION(0x0C0301CE, gd_cmd_seek, game::engine::gd_cmd_seek)
VS2_GAME_FUNCTION(0x0C03023C, engine_bios_vector_7_caller, game::engine::gd_call_7_framed)
VS2_GAME_FUNCTION(0x0C03024A, gd_cmd_play, game::engine::gd_cmd_play)
VS2_GAME_FUNCTION(0x0C03026C, gd_cmd_play2, game::engine::gd_cmd_play2)
VS2_GAME_FUNCTION(0x0C03028E, gd_cmd_pause, game::engine::gd_cmd_pause)
VS2_GAME_FUNCTION(0x0C03029E, gd_cmd_release, game::engine::gd_cmd_release)
VS2_GAME_FUNCTION(0x0C0302BC, gd_cmd_toc2, game::engine::gd_cmd_toc2)
VS2_GAME_FUNCTION(0x0C0302D8, gd_cmd_subcode, game::engine::gd_cmd_subcode)
VS2_GAME_FUNCTION(0x0C030308, engine_bios_vector_jump_9_thunk, game::engine::gd_call_9_thunk)
VS2_GAME_FUNCTION(0x0C03030E, gd_cmd_status, game::engine::gd_cmd_status)
