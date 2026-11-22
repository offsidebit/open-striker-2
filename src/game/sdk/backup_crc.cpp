// The checksum of the Katana SDK's backup (VMU) library.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {

// buCalcCRC: the CRC-16/CCITT of `size` bytes at `data` (polynomial 0x1021, initial value 0, most significant bit
// first), the checksum a VMU file header carries. The library keeps it in a full 32-bit word and never cuts it to
// 16 bits: each byte is sign-extended before it is shifted in, and bits shifted out above bit 15 are kept, so the
// upper half of the result is whatever accumulated there (the CRC proper is the low 16 bits).
uint32_t bu_calc_crc(uint32_t data, uint32_t size) {
    constexpr uint32_t kPolynomial = 0x1021, kTopBit = 0x8000;
    constexpr int kBitsPerByte = 8;
    uint32_t crc = 0;
    for (uint32_t i = 0; i < size; ++i) {
        crc ^= static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(data + i))) << kBitsPerByte;
        for (int bit = 0; bit < kBitsPerByte; ++bit) crc = (crc & kTopBit) != 0 ? (crc << 1) ^ kPolynomial : crc << 1;
    }
    return crc;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C023758, buCalcCRC, game::sdk::bu_calc_crc)
