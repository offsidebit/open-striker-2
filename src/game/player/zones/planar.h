// Planar distances as the player code measures them.
#pragma once
#include <cmath>

namespace vs2::game::player {

// Below this squared length (game value 9.99999941e-08, 0x33D6BF94) a distance counts as 0.
constexpr float kTinySquare = 0x1.ad7f28p-24f;

// Planar distance of (dx, dz): the squared length is dz * dz plus dx * dx (in that order); 0 when it is below
// kTinySquare.
inline float planar_distance(float dx, float dz) {
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return kTinySquare > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace vs2::game::player
