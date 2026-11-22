// CRC-16 checksum (table driven).
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCrcTable = 0x0C12A968;  // 256 halfwords
constexpr uint32_t kCrcInitial = 0x0000FFFF;

}  // namespace

// CRC-16 (table driven, MSB first, initial value 0xFFFF, result inverted).
uint32_t crc16(int32_t count, uint32_t data) {
    uint32_t crc = kCrcInitial;
    for (; count > 0; --count) {
        const uint32_t high = (crc & 0xFFFF) >> 8;
        const uint32_t index = high ^ load<uint8_t>(data++);
        const uint32_t entry = static_cast<uint32_t>(load<int16_t>(kCrcTable + index * 2));
        crc = ((crc & 0xFFFF) << 8) ^ entry;
    }
    return ~(crc & 0xFFFF) & 0xFFFF;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C043B08, util_crc16_table, game::engine::crc16)
