// The heading from the ball to the point of a ball AI record's current entry.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Ball AI record: 44-byte entries from the start, each with its point's x, z at +0 / +4.
constexpr uint32_t kEntryIndex = 132;  // u8: current entry
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryX = 0, kEntryZ = 4;

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kWorldBall = 14488;     // word: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;

}  // namespace

// ball_entry_heading @0C0B140C: binary angle (16 bits) of the entry's point seen from the ball.
uint32_t entry_heading(uint32_t record, ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(20);   // r13, pr, MACL, and the world and ball records kept at frame[0] / frame[4]
    const uint32_t entry = record + multiply_u16(kEntrySize, load<uint8_t>(record + kEntryIndex));
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[0], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    store<uint32_t>(frame[4], ball);
    const float dz = load<float>(entry + kEntryZ) - load<float>(ball + kBallZ);
    const float dx = load<float>(entry + kEntryX) - load<float>(ball + kBallX);
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B140C, ball_entry_heading, game::player::entry_heading)
