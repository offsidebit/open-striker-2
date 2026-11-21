// Folding of rotation triplets stored as floats holding 16-bit binary angles (0x8000 = 180 degrees).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::math {
namespace {

// |angle| of the low 16 bits taken as signed, as a 16-bit unsigned value (so -0x8000 gives 0x8000).
int32_t magnitude16(uint32_t angle) {
    const int32_t value = static_cast<int16_t>(angle);
    const uint32_t magnitude = value >= 0 ? static_cast<uint32_t>(value) : 0u - static_cast<uint32_t>(value);
    return static_cast<uint16_t>(magnitude);
}

}  // namespace

// Normalises 16 rotation triplets (x, y, z) in place: when both the z and the x angle are beyond +-90 degrees the
// triplet is replaced by the equivalent (x - 180, 180 - y, z - 180) - with the game's 0x7FFF / 0x7FFE for "180" -
// and every component is stored back as the float of its low 16 bits taken as signed.
void fold_angle_triplets(uint32_t triplets) {
    constexpr int32_t kTripletCount = 16;
    constexpr int32_t kQuarterTurn = 0x3FFF;
    constexpr uint32_t kHalfTurn = 0x7FFF, kHalfTurnForY = 0x7FFE;
    uint32_t p = triplets;
    for (int32_t i = 0; i < kTripletCount; ++i, p += 12) {
        const gfx::Float3 triplet(p);
        uint32_t x = op_ftrc(triplet.x());
        uint32_t y = op_ftrc(triplet.y());
        uint32_t z = op_ftrc(triplet.z());
        if (magnitude16(z) > kQuarterTurn && magnitude16(x) > kQuarterTurn) {
            y = kHalfTurnForY - y;
            z -= kHalfTurn;
            x -= kHalfTurn;
        }
        triplet.set_z(static_cast<float>(static_cast<int16_t>(z)));
        triplet.set_y(static_cast<float>(static_cast<int16_t>(y)));
        triplet.set_x(static_cast<float>(static_cast<int16_t>(x)));
    }
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0AA456, math_fold_angle_triplets, game::math::fold_angle_triplets)
