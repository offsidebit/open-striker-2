// sin and cos of a binary angle as the SH-4's `fsca` instruction gives them (the hardware table is modelled by
// the port's CPU core: the low 16 bits of the angle, evaluated in double precision and rounded to single).
// Code that used `fsca` gets its results bit-identical through this helper; trig.h holds the game's own
// software sine/cosine, which round differently.
#pragma once
#include <cmath>
#include <cstdint>

namespace vs2::game::math {

struct SineCosine {
    float sin, cos;
};

inline SineCosine fsca_sin_cos(uint32_t angle) {
    constexpr uint32_t kAngleMask = 0xFFFF;
    const double radians = static_cast<double>(angle & kAngleMask) * (2.0 * 3.14159265358979323846 / 65536.0);
    return {static_cast<float>(std::sin(radians)), static_cast<float>(std::cos(radians))};
}

}  // namespace vs2::game::math
