// Geometry helpers on points, angles and the object's saved state block.
#include <cmath>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::math {

// Closest point of the infinite line through A and B to the point P, written to (outX, outY):
//     t = (d . P - d . A) / (d . d),  d = B - A,  out = A + t d
// with the operations in the order of the original (a fused multiply-add is written `a * b + c`).
void project_point_on_line(uint32_t outX, uint32_t outY, float px, float py, float ax, float ay, float bx,
                           float by) {
    const float dx = bx - ax;
    const float dy = by - ay;
    float numerator = dx * px;
    numerator -= dx * ax;
    numerator -= dy * ay;
    numerator = dy * py + numerator;
    const float denominator = dx * dx + dy * dy;
    const float t = numerator / denominator;
    store<float>(outX, dx * t + ax);
    store<float>(outY, dy * t + ay);
}

// Moves the 16-bit angle `from` toward `to` by at most |step|: returns `to` when the signed 16-bit difference
// is smaller than |step| (taken modulo 65536), otherwise from +- step in the direction of `to`.
int32_t approach_angle16(int32_t from, int32_t to, int32_t step) {
    const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(to) - static_cast<uint32_t>(from));
    const uint32_t distance = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    const uint32_t limit =
        static_cast<uint16_t>(step >= 0 ? static_cast<uint32_t>(step) : 0u - static_cast<uint32_t>(step));
    if (static_cast<int32_t>(distance) < static_cast<int32_t>(limit)) return to;
    const int32_t direction = difference >= 0 ? 1 : -1;
    const uint32_t movement = static_cast<uint32_t>(direction) * static_cast<uint32_t>(step);
    return static_cast<int32_t>(static_cast<uint32_t>(from) + movement);
}

// Copies the object's 14-word state block (+0x20..+0x54) to or from a global buffer. Mode 0 saves (object ->
// buffer), any other mode restores (buffer -> object). Modes other than 1 are first checked: the block is only
// copied when |word at +0x20 as float| > 50.375 and |+0x28| < 5.785; returns 1 when copied, else 0.
int32_t obj_swap_state_block(uint32_t object, uint32_t modeRegister) {
    constexpr uint32_t kBlockOffset = 32;
    constexpr float kMinimumA = 50.375f, kMaximumB = 5.785f;
    constexpr uint32_t kSavedBlock = 0x0C2C02A0;
    // Word indices inside the block, in the order the original copies them.
    constexpr uint32_t kOrder[] = {4, 5, 6, 7, 8, 9, 0, 1, 2, 10, 11, 3, 12, 13};
    const uint32_t mode = modeRegister & 0xFF;
    if (mode != 1) {
        const gfx::Float3 block(object + kBlockOffset);   // the block starts with the checked floats at +0 and +8
        if (!(std::fabs(block.x()) > kMinimumA)) return 0;
        if (!(kMaximumB > std::fabs(block.z()))) return 0;
    }
    const gfx::WordBlock source(mode == 0 ? object + kBlockOffset : kSavedBlock);
    const gfx::WordBlock destination(mode == 0 ? kSavedBlock : object + kBlockOffset);
    for (uint32_t index : kOrder) destination.set_word(index, source.word(index));
    return 1;
}

// Copies the three cached floats of an object (starting at `vectorOffset`) to three output addresses; returns 0
// when the object's state word at `stateOffset` is -2 (the cache is not valid), else 1. The copy is done in both cases.
int32_t copy_cached_position(uint32_t object, uint32_t outX, uint32_t outY, uint32_t outZ, uint32_t stateOffset,
                             uint32_t vectorOffset) {
    constexpr int32_t kStateInvalid = -2;
    const int32_t state = load<int32_t>(object + stateOffset);
    const gfx::Float3 cached(object + vectorOffset);
    store<uint32_t>(outX, cached.x_bits());
    store<uint32_t>(outY, cached.y_bits());
    store<uint32_t>(outZ, cached.z_bits());
    return state != kStateInvalid;
}

int32_t obj_get_cached_pos_3978(uint32_t object, uint32_t outX, uint32_t outY, uint32_t outZ) {
    constexpr uint32_t kState = 0x3978, kVector = 0x3980;
    return copy_cached_position(object, outX, outY, outZ, kState, kVector);
}

int32_t obj_get_cached_pos_39a4(uint32_t object, uint32_t outX, uint32_t outY, uint32_t outZ) {
    constexpr uint32_t kState = 0x39A4, kVector = 0x39A8;
    return copy_cached_position(object, outX, outY, outZ, kState, kVector);
}

// A pair record holds two keys (+0, +4) with a value word each (+40, +44): returns the value of the key equal to
// `key`, masked with `mask`; 0 when neither matches.
int32_t obj_pair_get_field(uint32_t pair, int32_t key, uint32_t mask) {
    const gfx::ObjectPair record(pair);
    if (static_cast<uint32_t>(key) == record.first_index()) return record.word_0x28() & mask;
    if (static_cast<uint32_t>(key) == record.second_index()) return record.word_0x2c() & mask;
    return 0;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C072CE4, obj_swap_state_block, game::math::obj_swap_state_block)
VS2_GAME_FUNCTION(0x0C07352E, obj_get_cached_pos_3978, game::math::obj_get_cached_pos_3978)
VS2_GAME_FUNCTION(0x0C073564, obj_get_cached_pos_39a4, game::math::obj_get_cached_pos_39a4)
VS2_GAME_FUNCTION(0x0C07A474, math_approach_angle16, game::math::approach_angle16)
VS2_GAME_FUNCTION(0x0C07A8E8, obj_pair_get_field, game::math::obj_pair_get_field)
VS2_GAME_FUNCTION(0x0C109E36, math_project_point_on_line, game::math::project_point_on_line)
