// Small vector helpers (see vector.h).
#include "math/vector.h"

#include <cfloat>
#include <cmath>

namespace vs2::game::math {

float inverse_sqrt(float x) {
    if (x == 0.0f) return FLT_MAX;
    return 1.0f / std::sqrt(x);
}

float length(uint32_t v) {
    const Vec3 a = load_vec3(v);
    return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
}

float scale_to_length(uint32_t out, uint32_t v, float newLength) {
    const float oldLength = length(v);
    const float scale = newLength / oldLength;
    // Component by component, so that `out` may be `v`.
    store_float(out + 0, load_float(v + 0) * scale);
    store_float(out + 4, load_float(v + 4) * scale);
    store_float(out + 8, load_float(v + 8) * scale);
    return oldLength;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C027360, math_inv_sqrt, game::math::inverse_sqrt)
VS2_GAME_FUNCTION(0x0C02A160, vec3_length, game::math::length)
VS2_GAME_FUNCTION(0x0C02A100, vec_scale_to_len, game::math::scale_to_length)
