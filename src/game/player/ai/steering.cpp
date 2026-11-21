// AI steering: turning a computer-controlled player toward a point on the pitch.
//
// The steering request is a small record: +0x00 the entity whose position is compared, +0x04 the player record that
// receives the target, +0x0E a mode byte (zero: steer only outside a distance band; non-zero: steer when far away or
// when the heading differs enough).
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

class SteerRequest : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t entity() const { return load<uint32_t>(at(0x00)); }  // +0x00: entity whose position is the origin
    uint32_t player() const { return load<uint32_t>(at(0x04)); }  // +0x04: player record that is steered
    int8_t precise() const { return load<int8_t>(at(0x0E)); }     // +0x0E: non-zero selects the heading test
};

constexpr uint32_t kEntityX = 0x470;          // entity position x (float)
constexpr uint32_t kEntityZ = 0x478;          // entity position z (float)
constexpr uint32_t kPlayerHeading = 0xCC;     // s16 heading of the steered player
constexpr uint32_t kPlayerTargetDistance = 0x220;  // float: distance to the steering target
constexpr uint32_t kPlayerTimer = 0x108;      // word: steering timer

constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(player, mode, heading, x, z)

}  // namespace

// ai_steer_to_point @0C0A408E: distance from the request's entity to (x, z); unless the player is already inside
// the dead band (0.5 .. 1.2 in the plain mode; within 0.4 and a heading within 8191 units in the precise mode), it
// hands the point to the player as a target, records the distance and starts the steering timer at 25.
void steer_to_point(uint32_t request, int32_t mode, uint32_t heading, float x, float z) {
    constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)
    constexpr float kPlainNear = 0.5f;
    constexpr float kPlainFar = 0x1.333332p+0f;     // game value 1.19999993 (0x3F999999)
    constexpr float kPreciseFar = 0x1.999998p-2f;   // game value 0.399999976 (0x3ECCCCCC)
    constexpr int32_t kHeadingTolerance = 8191;
    constexpr uint32_t kSteerTime = 25;

    const SteerRequest req(request);
    const uint32_t entity = req.entity();
    const uint32_t player = req.player();
    const float dx = load<float>(entity + kEntityX) - x;
    const float dz = load<float>(entity + kEntityZ) - z;
    const float dzSquare = dz * dz;
    const float square = dx * dx + dzSquare;
    const float distance = kTinySquare > square ? 0.0f : std::sqrt(square);

    bool steer;
    if (req.precise() == 0) {
        // Steer when closer than 0.5 or farther than 1.2.
        steer = kPlainNear > distance || distance > kPlainFar;
    } else if (distance > kPreciseFar) {
        steer = true;
    } else {
        const int32_t difference = static_cast<int16_t>(heading - load<int16_t>(player + kPlayerHeading));
        const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
        steer = magnitude > kHeadingTolerance;
    }
    if (!steer) return;

    GuestFrame frame(16);  // three saved registers (one float), the return address, one local byte
    store<int8_t>(frame[0], static_cast<int8_t>(mode));  // the original keeps the mode byte in its frame
    call_game<void>(kSetTargetPos, player, static_cast<int32_t>(static_cast<int8_t>(mode)), heading, x, z);
    store<float>(player + kPlayerTargetDistance, distance);
    store<uint32_t>(player + kPlayerTimer, kSteerTime);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A408E, ai_steer_to_point, game::player::steer_to_point)
