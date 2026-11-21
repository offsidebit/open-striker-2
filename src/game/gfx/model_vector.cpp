// A float triple of the model drawing code (0C18A900), read by the model draw routine at 0C0388B4, and the copy of
// it at 0C18A910 that the same routine's inner loop reads. What the vector stands for is not established.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {

// Stores (x, y, z) as the vector and copies it, as a 12-byte struct assignment, to its working copy.
void gfx_store_vec3_and_copy(float x, float y, float z) {
    constexpr uint32_t kVector = 0x0C18A900, kWorkingCopy = 0x0C18A910;
    constexpr uint32_t kVectorBytes = 12;
    store<float>(kVector + 0, x);
    store<float>(kVector + 4, y);
    store<float>(kVector + 8, z);
    copy_struct_words(kWorkingCopy, kVector, kVectorBytes);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02B790, gfx_store_vec3_and_copy, game::gfx::gfx_store_vec3_and_copy)
