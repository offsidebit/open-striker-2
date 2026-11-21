// Distances and zone classifications of a player against points, thresholds and angle words.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// A distance is classified against up to three thresholds. Each test reads one of two mode bytes - which one depends
// on whether the distance lies beyond the threshold - and the band is the first one whose mode byte equals this.
constexpr int8_t kModeSelected = 2;

int8_t mode_for(const Player& player, bool beyondThreshold) {
    return load<int8_t>(player.address() + (beyondThreshold ? Player::kModeBeyond : Player::kModeWithin));
}

}  // namespace

// Maps a direction index 0..7 to a 16-bit angle word. The side flag mirrors the result (a half turn for most
// directions); any index without an entry of its own gives the same angle as 6.
int32_t facing_angle_code(uint32_t playerAddress, int32_t direction) {
    struct AnglePair {
        int32_t normal;    // side flag clear
        int32_t mirrored;  // side flag set
    };
    AnglePair pair;
    switch (direction) {
        case 0: pair = {0x5FFF, 0xDFFF}; break;
        case 1: pair = {0x3FFF, 0xBFFF}; break;
        case 2: pair = {0x1FFF, 0x9FFF}; break;
        case 3: pair = {0x7FFF, 0x0000}; break;
        case 4: pair = {0x0000, 0x7FFF}; break;
        case 5: pair = {0x9FFF, 0x1FFF}; break;
        case 7: pair = {0xDFFF, 0x5FFF}; break;
        default: pair = {0xBFFF, 0x3FFF}; break;
    }
    return Player(playerAddress).sideFlag() == 0 ? pair.normal : pair.mirrored;
}

// Distance from (x, z) to one of the player's two stored positions (+0x2E8 when `which` is 3, else +0x2F0), or 0 when
// the squared distance is below a tiny threshold (the points coincide).
float distance_to_point(uint32_t player, uint32_t which, float x, float z) {
    constexpr float kCoincidentSquared = 9.999999406318238e-08f;
    const uint32_t position = player + (which == 3 ? Player::kStoredPositionA : Player::kStoredPositionB);
    const float dx = x - load<float>(position);
    const float dz = z - load<float>(position + 4);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    if (kCoincidentSquared > squared) return 0.0f;
    return std::sqrt(squared);
}

// Distance band 0..3 for a distance, against the three increasing thresholds at +0x2C0.
int32_t distance_band(uint32_t player, float distance) {
    for (int32_t band = 0; band < 3; ++band) {
        const float threshold = load<float>(player + Player::kBandThresholds + 4 * band);
        if (mode_for(Player(player), distance > threshold) == kModeSelected) return band;
    }
    return 3;
}

// The same classification against the player's two extents (+0x48 and +0x4C, each scaled by 17.5) with a threshold
// of 0 between them: bands 0 (inner extent), 1 (zero), 2 (outer extent), else 3.
int32_t extent_band(uint32_t player, float distance) {
    constexpr float kExtentScale = 17.5f;
    const Player view(player);
    if (mode_for(view, distance > load<float>(player + Player::kInnerExtent) * kExtentScale) == kModeSelected) return 0;
    if (mode_for(view, distance > 0.0f) == kModeSelected) return 1;
    if (mode_for(view, distance > load<float>(player + Player::kOuterExtent) * kExtentScale) == kModeSelected) return 2;
    return 3;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1001FC, player_facing_angle_code, game::player::facing_angle_code)
VS2_GAME_FUNCTION(0x0C100308, player_distance_to_point, game::player::distance_to_point)
VS2_GAME_FUNCTION(0x0C1003FC, player_distance_band, game::player::distance_band)
VS2_GAME_FUNCTION(0x0C100456, player_extent_band, game::player::extent_band)
