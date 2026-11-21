// Additive checksum of the save data block at 0x0C2DBD9C: the sum of its 2188 signed halfwords plus 0xFFFF,
// stored after the data as a halfword followed by its complement.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSaveData = 0x0C2DBD9C;
constexpr int32_t kDataHalfwords = 2188;
constexpr uint32_t kChecksumOffset = 4376;      // right after the data
constexpr uint32_t kComplementOffset = 4378;
constexpr uint32_t kChecksumBias = 0xFFFF;
constexpr uint32_t kLoadedChecksum = 0x0C349F2E;  // halfword: checksum of the block as loaded
constexpr uint32_t kDataInvalid = 0x0C349F2C;     // byte: non-zero marks the data invalid

// Sum of the first `count` halfwords of the block, sign-extended, wrapping at 32 bits.
uint32_t sum_halfwords(int32_t count) {
    uint32_t sum = 0;
    for (int32_t i = 0; i < count; ++i) {
        sum += static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kSaveData + 2 * static_cast<uint32_t>(i))));
    }
    return sum;
}

}  // namespace

// Computes the checksum, stores it and its complement after the data and returns it (all 32 bits).
uint32_t checksum_compute() {
    const uint32_t checksum = sum_halfwords(kDataHalfwords) + kChecksumBias;
    store<uint16_t>(kSaveData + kChecksumOffset, static_cast<uint16_t>(checksum));
    store<uint16_t>(kSaveData + kComplementOffset, static_cast<uint16_t>(~checksum));
    return checksum;
}

// 1 when the low 16 bits of the sum over the data and the stored checksum and complement (2190 halfwords)
// equal the stored checksum.
int checksum_verify() {
    const uint32_t sum = sum_halfwords(kDataHalfwords + 2) & 0xFFFF;
    return load<uint16_t>(kSaveData + kChecksumOffset) == sum ? 1 : 0;
}

// 1 when the data's checksum equals the checksum recorded at load time and the data is not marked invalid.
int checksum_matches_loaded() {
    const uint32_t checksum = (sum_halfwords(kDataHalfwords) + kChecksumBias) & 0xFFFF;
    int valid = load<uint16_t>(kLoadedChecksum) == checksum ? 1 : 0;
    if (load<int8_t>(kDataInvalid) != 0) valid = 0;
    return valid;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11DD38, save_checksum_compute, game::save::checksum_compute)
VS2_GAME_FUNCTION(0x0C11DD78, save_checksum_verify, game::save::checksum_verify)
VS2_GAME_FUNCTION(0x0C11DD9E, save_check_valid, game::save::checksum_matches_loaded)
