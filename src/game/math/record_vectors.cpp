// 2-vector and 3-vector helpers working on vectors stored in guest memory records.
#include <cstdint>
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::math {
// out = a + b for 2-vectors.
void vec_add2(uint32_t out, uint32_t a, uint32_t b) {
    const gfx::Float3 first(a), second(b), sum(out);
    sum.set_x(first.x() + second.x());
    sum.set_y(first.y() + second.y());
}

// Copies the three words at +0x30, +0x34 and +0x38 of a record to three output addresses.
void vec_copy_xyz_0x30(uint32_t record, uint32_t outX, uint32_t outY, uint32_t outZ) {
    constexpr uint32_t kVector = 0x30;
    const gfx::Float3 vector(record + kVector);
    store<uint32_t>(outX, vector.x_bits());
    store<uint32_t>(outY, vector.y_bits());
    store<uint32_t>(outZ, vector.z_bits());
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C109950, vec_copy_xyz_0x30, game::math::vec_copy_xyz_0x30)
VS2_GAME_FUNCTION(0x0C109E9C, vec_add2, game::math::vec_add2)
