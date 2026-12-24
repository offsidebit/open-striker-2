// The heading a team record's player needs to meet the tracked ball some frames ahead.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/functions.h"
#include "math/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordPlayer = 0;     // word: the player record
constexpr uint32_t kRecordHeading = 132;  // word: the heading kept when no position is predicted
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kContextWorld = 4;

}  // namespace

// player_predicted_ball_heading @0C0E4E9A: binary angle (16 bits) from the player to where match_track_pos puts the
// ball `frames` ahead, or the record's kept heading when it predicts nothing.
uint32_t predicted_ball_heading(uint32_t record, uint32_t frames, ContextPointer context) {
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    float a = 0.0f, b = 0.0f;
    const uint32_t found = static_cast<uint32_t>(call::match_track_pos(load<uint32_t>(context.address + kContextWorld), frames,
                                               a, b));
    if (found == 0) return load<uint32_t>(record + kRecordHeading);
    const float dz = b - load<float>(player + kPlayerZ);
    const float dx = a - load<float>(player + kPlayerX);
    return static_cast<uint16_t>(call::math_atan2_fixed(dx, dz));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E4E9A, player_predicted_ball_heading, game::player::predicted_ball_heading)
