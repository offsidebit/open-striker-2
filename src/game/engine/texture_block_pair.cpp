// Allocating a pair of equally sized video-memory buffers in one block: in the 64-bit access
// area consecutive words alternate between the two memory banks, so a block of twice the size
// holds one buffer in each bank.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kAllocBlock = 0x0C055DF2;   // (0, bytes, address out, 8192) -> 0 on success
constexpr uint32_t kEncodeAddress = 0x0C0570DE;  // tex_encode_addr: 64-bit area address -> bank address
constexpr int32_t kAlignment = 32;
constexpr int32_t kAllocFlags = 8192;
constexpr uint32_t kSecondBank = 4;              // the second bank's half starts one word in

}  // namespace

// Rounds `size` up to a multiple of 32, allocates a block of twice that size and replaces the
// block address in *first with the first bank's address, storing the second bank's in *second.
// Returns the allocator's status (0 = success, nothing is stored otherwise).
int32_t tex_alloc_bank_pair(int32_t size, uint32_t first, uint32_t second) {
    GuestFrame frame(24);  // four saved registers, pr and one local
    const int32_t remainder = size % kAlignment;  // negative for a negative size, as in the original
    uint32_t rounded = static_cast<uint32_t>(size);
    if (remainder != 0) rounded += static_cast<uint32_t>(kAlignment - remainder);
    const int32_t status = call_game<int32_t>(kAllocBlock, 0, rounded << 1, first, kAllocFlags);
    if (status == 0) {
        const uint32_t block = load<uint32_t>(first);
        store<uint32_t>(first, call_game<uint32_t>(kEncodeAddress, block));
        store<uint32_t>(second, call_game<uint32_t>(kEncodeAddress, block + kSecondBank));
    }
    return status;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C054F40, tex_alloc_bank_pair, game::engine::tex_alloc_bank_pair)
