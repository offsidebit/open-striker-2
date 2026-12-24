// sin and cos of a binary angle as the SH-4's `fsca` instruction gives them (the hardware table is modelled by
// the port's CPU core, vs2::fsca_sine / fsca_cosine in sh4ctx.h, exact zeros at the quarter turns included).
// Code that used `fsca` gets its results bit-identical through this helper; trig.h holds the game's own
// software sine/cosine, which round differently.
#pragma once
#include <cstdint>

#include "sh4ctx.h"

namespace vs2::game::math {

struct SineCosine {
    float sin, cos;
};

inline SineCosine fsca_sin_cos(uint32_t angle) {
    const FscaResult result = fsca(angle);
    return {result.sine, result.cosine};
}

}  // namespace vs2::game::math
