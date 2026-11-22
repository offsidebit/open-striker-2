// Small string and block helpers used by the storage code.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kStringLength = 0x0C035CF8;  // counts at most 12 characters
constexpr uint32_t kCopyBytes = 0x0C03F440;     // (source, destination, count)
constexpr uint32_t kCrc16 = 0x0C043B08;         // (byte count, data)

// I/O request record fields.
constexpr uint32_t kRequestError = 2;           // halfword: nonzero when the request failed
constexpr uint32_t kRequestBlocks = 12;         // word: address of the block array
constexpr uint32_t kRequestBlockIndex =
    40;     // word: index of the block to check (blocks are 64 bytes, first one skipped)
constexpr uint32_t kRequestPayloadBuffer = 48;  // word: where the 60 payload bytes are copied

// Block layout: halfword marker, 60 payload bytes, halfword CRC of the first 62 bytes.
constexpr uint32_t kBlockSizeShift = 6;
constexpr uint32_t kPayloadOffset = 2;
constexpr uint32_t kPayloadSize = 60;
constexpr uint32_t kCrcCoveredBytes = 62;
constexpr uint32_t kCrcOffset = 62;
constexpr uint32_t kBlankMarker = 0xFFFF;       // a block that was never written has no CRC to check

constexpr int32_t kResultOk = 0;
constexpr int32_t kResultBadCrc = -4;
constexpr int32_t kResultRequestFailed = -6;

}  // namespace

// True when the NUL-terminated strings have the same length (counted up to
// 12 characters) and the same characters up to that length.
uint32_t strings_equal_limited(uint32_t first, uint32_t second) {
    GuestFrame frame(16);
    const uint32_t length = call_game<uint32_t>(kStringLength, first);
    if (call_game<uint32_t>(kStringLength, second) != length) return 0;
    if (static_cast<int32_t>(length) <= 0) return 1;
    uint32_t a = first;
    uint32_t b = second;
    int32_t i = 0;
    do {
        if (load<int8_t>(b) != load<int8_t>(a)) return 0;
        ++i;
        ++a;
        ++b;
    } while (i < static_cast<int32_t>(length));
    return 1;
}

// Checks the block `request.block_index` of an I/O request: copies its 60
// payload bytes to the request's buffer, then verifies the CRC unless the
// block was never written. 0 on success, -4 on CRC mismatch, -6 when the
// request already carries an error.
int32_t check_block_crc(uint32_t request) {
    GuestFrame frame(12);
    if (load<uint16_t>(request + kRequestError) != 0) return kResultRequestFailed;
    const uint32_t block = load<uint32_t>(request + kRequestBlocks) +
                           ((load<uint32_t>(request + kRequestBlockIndex) + 1) << kBlockSizeShift);
    call_game<void>(kCopyBytes, block + kPayloadOffset, load<uint32_t>(request + kRequestPayloadBuffer), kPayloadSize);
    if (load<uint16_t>(block) == kBlankMarker) return kResultOk;
    const uint32_t crc = call_game<uint32_t>(kCrc16, kCrcCoveredBytes, block) & 0xFFFF;
    return load<uint16_t>(block + kCrcOffset) == crc ? kResultOk : kResultBadCrc;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C035D12, str_equal_len, game::engine::strings_equal_limited)
VS2_GAME_FUNCTION(0x0C03F7AC, io_block_check_crc16, game::engine::check_block_crc)
