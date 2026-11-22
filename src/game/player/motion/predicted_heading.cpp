// The heading a team record's player needs to meet the tracked ball some frames ahead.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrackPosition = 0x0C071DB2;  // match_track_pos(world, frames, &x, &z) -> 0 when none

constexpr uint32_t kRecordPlayer = 0;     // word: the player record
constexpr uint32_t kRecordHeading = 132;  // word: the heading kept when no position is predicted
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kContextWorld = 4;

}  // namespace

// player_predicted_ball_heading @0C0E4E9A: binary angle (16 bits) from the player to where match_track_pos puts the
// ball `frames` ahead, or the record's kept heading when it predicts nothing.
uint32_t predicted_ball_heading(uint32_t record, uint32_t frames, ContextPointer context) {
    GuestFrame frame(20);   // r13, pr; the predicted x, z at frame[0] / frame[4] and the record at frame[8]
    store<uint32_t>(frame[8], record);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t found = call_game<uint32_t>(kTrackPosition, load<uint32_t>(context.address + kContextWorld), frames,
                                               frame[0], frame[4]);
    if (found == 0) return load<uint32_t>(load<uint32_t>(frame[8]) + kRecordHeading);
    const float dz = load<float>(frame[4]) - load<float>(player + kPlayerZ);
    const float dx = load<float>(frame[0]) - load<float>(player + kPlayerX);
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E4E9A, player_predicted_ball_heading, game::player::predicted_ball_heading)
