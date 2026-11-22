// Synchronous sector reads on top of the file request layer.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;   // global holding the address of the engine context
constexpr uint32_t kContextRequest = 20;           // context word: address of the shared file request
constexpr uint32_t kRequestSetup = 0x0C0214DE;     // (request, buffer, second, byte size) -> request or 0
constexpr uint32_t kReadAligned = 0x0C0217E0;      // (request, buffer, size), size a multiple of 32
constexpr uint32_t kReadUnaligned = 0x0C021708;    // (request, buffer, size)
constexpr uint32_t kRequestFinish = 0x0C02144C;    // (request) -> final status
constexpr uint32_t kReadSync = 0x0C02167A;

constexpr uint32_t kSectorShift = 11;              // 2048-byte sectors
constexpr uint32_t kAlignmentMask = 31;
constexpr int32_t kMaxAttempts = 20000;
constexpr uint32_t kRequestPosition = 20;          // request fields: current position and end
constexpr uint32_t kRequestEnd = 16;
constexpr int32_t kErrorNoRequest = -13;
constexpr int32_t kErrorTimeout = -21;

}  // namespace

// Prepares the shared request for `count` sectors and reads them
// synchronously. -13 when the request could not be set up.
int32_t read_sectors(uint32_t second, uint32_t count, uint32_t size_argument) {
    GuestFrame frame(16);
    const uint32_t request = load<uint32_t>(load<uint32_t>(kContextPointer) + kContextRequest);
    const uint32_t prepared = call_game<uint32_t>(kRequestSetup, request, 0u, second, count << kSectorShift);
    if (prepared == 0) return kErrorNoRequest;
    return static_cast<int32_t>(call_game<uint32_t>(kReadSync, prepared, count, size_argument));
}

// Reads `size` bytes of the request into `buffer`, retrying the reader up
// to 20000 times while it makes no progress; the final status of the
// request is returned (-21 when the attempts ran out).
int32_t read_synchronously(uint32_t request, uint32_t buffer, uint32_t size) {
    GuestFrame frame(32);
    const bool aligned = (size & kAlignmentMask) == 0;
    int32_t status = 0;
    int32_t attempts = 0;
    while (attempts < kMaxAttempts) {
        status =
            static_cast<int32_t>(call_game<uint32_t>(aligned ? kReadAligned : kReadUnaligned, request, buffer, size));
        if (status != 0) break;
        if (buffer == 0) break;
        if (static_cast<int32_t>(load<uint32_t>(request + kRequestPosition)) >=
            static_cast<int32_t>(load<uint32_t>(request + kRequestEnd))) {
            break;
        }
        ++attempts;  // (the original also idles for 50000 empty iterations here)
    }
    if (attempts == kMaxAttempts) return kErrorTimeout;
    if (status >= 0) status = static_cast<int32_t>(call_game<uint32_t>(kRequestFinish, request));
    return status;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0203EC, file_read_sectors, game::engine::read_sectors)
VS2_GAME_FUNCTION(0x0C02167A, file_read_sync, game::engine::read_synchronously)
