// Heading toward the event track: a player turns toward the first point of the world's event track that is close
// enough for how far along the track it lies - entry n (n = 1..15) is taken as soon as its distance from the player
// is at most 3n/8 (squared distance times 64/9 not above n squared); when none qualifies, entry 15 is used. The
// player's heading (+44) steps toward the direction of that point by at most 8191 (an eighth of a turn) and the
// new heading is returned.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrackPos = 0x0C071DB2;       // match_track_pos(world, index, out x, out z)
constexpr uint32_t kStepTowardMasked = 0x0C05AB7C;  // s16_step_toward_masked(current, target, max step)

constexpr uint32_t kContextAngle = 0;   // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;   // word: world record holding the event track

constexpr uint32_t kPlayerHeading = 44;           // word: heading, low 16 bits
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position

constexpr int32_t kFirstEntry = 1, kEntryLimit = 16;
constexpr float kReachScale = 0x1.C71C6Ep+2f;  // game value 7.11111021, about 64/9
constexpr int32_t kMaxStep = 8191;

}  // namespace

// ai_step_heading_to_track
uint32_t step_heading_to_track(uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(36);  // four saved registers, a saved float, return address, MACL and the track point x/z
    const uint32_t pointX = frame[0], pointZ = frame[4];
    for (int32_t entry = kFirstEntry; entry < kEntryLimit; ++entry) {
        call_game<void>(kTrackPos, load<uint32_t>(context.address + kContextWorld), entry, pointX, pointZ);
        const float dx = load<float>(pointX) - load<float>(player + kPlayerX);
        const float dz = load<float>(pointZ) - load<float>(player + kPlayerZ);
        const uint32_t entrySquared = multiply_32(entry, entry);
        const float distanceSquared = dx * dx + dz * dz;
        if (!(distanceSquared * kReachScale > static_cast<float>(static_cast<int32_t>(entrySquared)))) break;
    }
    const float dz = load<float>(pointZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(pointX) - load<float>(player + kPlayerX);
    const uint32_t angleFunction = load<uint32_t>(context.address + kContextAngle);
    const int16_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
    return call_game<uint32_t>(kStepTowardMasked, load<uint32_t>(player + kPlayerHeading),
                               static_cast<uint32_t>(static_cast<uint16_t>(angle)), kMaxStep);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C064B00, ai_step_heading_to_track, game::player::step_heading_to_track)
