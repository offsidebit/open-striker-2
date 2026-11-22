// Installing the GD file system server context: the block the caller provides becomes the context the global
// pointer 0C18A4F8 designates, its fields are cleared, its file request table (84-byte requests from +4224) set up,
// and the disc is then mounted by the routine at 0C02047C, which the original reaches by a tail branch.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kServerPointer = 0x0C18A4F8;    // global holding the address of the server context
constexpr uint32_t kGetDeviceTable = 0x0C03034C;   // util_get_ptr_table() -> the disc device's handler table
constexpr uint32_t kNodeInit = 0x0C02152C;         // engine_file_node_init(node, value) -> the value
constexpr uint32_t kRequestInit = 0x0C020BBE;      // file_req_init(request, buffer, bytes, sectors)
constexpr uint32_t kMount = 0x0C02047C;            // the mount routine (reads this frame's block word, see below)

// Server context fields.
constexpr uint32_t kMaxOpenFiles = 0;         // u32: the table holds this many requests plus one
constexpr uint32_t kNode = 16;                // three-word list node, middle word set by engine_file_node_init
constexpr uint32_t kHandlers = 12;            // the device's handler table
constexpr uint32_t kSharedRequest = 20, kSecondRequest = 24;
constexpr uint32_t kCurrentRequest = 28, kWord32 = 32, kWord36 = 36, kWord52 = 52;
constexpr uint32_t kInstalled = 56;           // s16: 1 once mounted
constexpr uint32_t kHalf58 = 58;              // u16
constexpr uint32_t kFifthArgument = 60;
constexpr uint32_t kRequests = 4224, kRequestBytes = 84, kRequestState = 76;

constexpr int32_t kErrorUnaligned = -14;
constexpr uint32_t kAlignmentMask = 31;
constexpr uint32_t kImaskShift = 4, kImaskBits = 0xF0;

uint32_t server() { return load<uint32_t>(kServerPointer); }

}  // namespace

// file_ctx_init(max open files, block, b, c, [e]): installs `block` (32-byte aligned, else -14) as the server
// context unless one is already installed (s16 +56 == 1: returns 0). The device's handler entry 0 runs first; the
// context is filled with all interrupts masked, and the mount routine follows as a tail call, whose result is
// returned.
int32_t file_ctx_init(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node) {
    const uint32_t fifth = stack_argument(0);
    {
        GuestFrame frame(40);   // r8, r12..r14, pr and five locals
        // The mount routine reads the block word at frame[0] from its own frame without writing it, so it is kept
        // exactly where the original stores it.
        store<uint32_t>(frame[4], maxOpenFiles);
        store<uint32_t>(frame[0], block);
        store<uint32_t>(frame[16], nodeValue);
        store<uint32_t>(frame[12], node);
        const uint32_t current = server();
        if (current != 0 && load<int16_t>(current + kInstalled) == 1) return 0;
        if (load<uint32_t>(frame[0]) & kAlignmentMask) return kErrorUnaligned;
        const uint32_t handlers = call_game<uint32_t>(kGetDeviceTable);
        // Handler entry 0 (gd_bios_call_3_ret1, into the GD BIOS) gets the server pointer the original still has in
        // r4 and the caller's r5..r7.
        call_game(load<uint32_t>(handlers), current);

        store<uint32_t>(frame[8], (get_sr(&g_cpu) >> kImaskShift) & 15);
        set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | kImaskBits);
        store<uint32_t>(kServerPointer, load<uint32_t>(frame[0]));
        store<uint16_t>(load<uint32_t>(frame[0]) + kInstalled, 0);
        store<uint32_t>(server() + kWord32, 0);
        store<uint32_t>(server() + kMaxOpenFiles, load<uint32_t>(frame[4]));
        const uint32_t nodeWord = server() + kNode;
        store<uint32_t>(nodeWord,
                        call_game<uint32_t>(kNodeInit, load<uint32_t>(frame[12]), load<uint32_t>(frame[16])));
        store<uint32_t>(server() + kHandlers, handlers);
        store<uint32_t>(server() + kCurrentRequest, 0);
        store<uint16_t>(server() + kHalf58, 0);
        store<uint32_t>(server() + kWord36, 0);
        store<uint32_t>(server() + kWord52, 0);
        store<uint32_t>(server() + kFifthArgument, fifth);
        // One request more than the maximum (the count is read again at every step), each owned by the server.
        uint32_t request = server() + kRequests;
        for (int32_t index = 0; index < static_cast<int32_t>(load<uint32_t>(server()) + 1); ++index) {
            store<uint16_t>(request + kRequestState, 0);
            store<uint32_t>(request, server());
            request += kRequestBytes;
        }
        store<uint32_t>(server() + kSharedRequest, server() + kRequests);
        store<uint32_t>(server() + kSecondRequest, server() + kRequests + kRequestBytes);
        call_game(kRequestInit, load<uint32_t>(server() + kSharedRequest), 0, 0, 0);
        set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | (load<uint32_t>(frame[8]) & 15) << kImaskShift);
    }
    return tail_call_game<int32_t>(kMount);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02078C, file_ctx_init, game::engine::file_ctx_init)
