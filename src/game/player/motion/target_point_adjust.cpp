// The three point adjusters ai_set_target_point_refined chooses from (by the AI record's kind). Each takes the AI
// record, two output pointers and the requested point (x, z), and writes a refined point.
//
// All three move the point half way towards the AI record's player along one axis - x or z, chosen per adjuster -
// and keep the halved coordinate only when the heading from the player to the halved point turns by more than
// about one degree (182/65536 of a turn) from the heading to the requested point, or lies more than about two
// degrees (364) from the record's reference heading (+640). The other coordinate is written unchanged.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI record.
constexpr uint32_t kAiPlayer = 0;             // word: the player record
constexpr uint32_t kAiDistanceLimit = 148;    // float
constexpr uint32_t kAiMarkedSlot = 220;       // s32: slot of the marked player, -2 for none
constexpr uint32_t kAiReferenceHeading = 640; // word: binary angle (only the low 16 bits matter)
constexpr int32_t kNoMarkedSlot = -2;

// Player record.
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats

// Match context and world.
constexpr uint32_t kContextWorld = 4;         // word: the world record
constexpr uint32_t kContextPlayers = 196;     // words per slot: player records
constexpr uint32_t kWorldBall = 14488;        // word in the world record: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;   // floats

constexpr int32_t kTurnLimit = 182;           // about one degree
constexpr int32_t kReferenceLimit = 364;      // about two degrees
constexpr float kMinSquaredDistance = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

enum class Axis { X, Z };

uint32_t heading(ContextPointer context, float dx, float dz) {
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

// |a - b| of two binary angles, as the 16-bit difference.
uint32_t angle_gap(uint32_t a, uint32_t b) {
    const int32_t gap = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(gap < 0 ? -gap : gap);
}

// Planar distance, zero below a tiny squared distance.
float guarded_distance(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinSquaredDistance > squared ? 0.0f : std::sqrt(squared);
}

// Writes the refined point: the halved axis first, then the other one.
void write_refined_point(ContextPointer context, uint32_t player, uint32_t direct, uint32_t reference, Axis axis,
                         uint32_t outX, uint32_t outZ, float x, float z) {
    if (axis == Axis::X) {
        const float playerX = load<float>(player + kPlayerX);
        const float halfX = (x + playerX) / 2.0f;
        const uint32_t halved = heading(context, halfX - playerX, z - load<float>(player + kPlayerZ));
        const bool useHalf = angle_gap(halved, direct) > kTurnLimit || angle_gap(halved, reference) > kReferenceLimit;
        store<float>(outX, useHalf ? halfX : x);
        store<float>(outZ, z);
    } else {
        const float playerZ = load<float>(player + kPlayerZ);
        const float halfZ = (z + playerZ) / 2.0f;
        const uint32_t halved = heading(context, x - load<float>(player + kPlayerX), halfZ - playerZ);
        const bool useHalf = angle_gap(halved, direct) > kTurnLimit || angle_gap(halved, reference) > kReferenceLimit;
        store<float>(outZ, useHalf ? halfZ : z);
        store<float>(outX, x);
    }
}

uint32_t direct_heading(ContextPointer context, uint32_t player, float x, float z) {
    return heading(context, x - load<float>(player + kPlayerX), z - load<float>(player + kPlayerZ));
}

}  // namespace

// player_adjust_point_angle @0C0C8930: halves along the axis on which the point lies farther from the player.
void adjust_point_angle(uint32_t ai, uint32_t outX, uint32_t outZ, ContextPointer context, float x, float z) {
    GuestFrame frame(44);   // five registers, four floats, pr and the AI record kept at frame[0]
    store<uint32_t>(frame[0], ai);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    const uint32_t direct = direct_heading(context, player, x, z);
    const uint32_t reference = load<uint32_t>(load<uint32_t>(frame[0]) + kAiReferenceHeading);
    const float gapX = std::fabs(load<float>(player + kPlayerX) - x);
    const float gapZ = std::fabs(load<float>(player + kPlayerZ) - z);
    const Axis axis = gapZ > gapX ? Axis::Z : Axis::X;
    write_refined_point(context, player, direct, reference, axis, outX, outZ, x, z);
}

// player_adjust_point_clamp @0C0C8C68: without a marked player the point is kept; otherwise it is halved along
// the axis on which the point lies nearer to the marked player.
void adjust_point_marked(uint32_t ai, uint32_t outX, uint32_t outZ, ContextPointer context, float x, float z) {
    GuestFrame frame(44);   // six registers, four floats, pr
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    if (load<int32_t>(ai + kAiMarkedSlot) == kNoMarkedSlot) {
        store<float>(outZ, z);
        store<float>(outX, x);
        return;
    }
    const uint32_t marked = load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(ai + kAiMarkedSlot));
    const uint32_t direct = direct_heading(context, player, x, z);
    const uint32_t reference = load<uint32_t>(ai + kAiReferenceHeading);
    const float gapX = std::fabs(load<float>(marked + kPlayerX) - x);
    const float gapZ = std::fabs(load<float>(marked + kPlayerZ) - z);
    const Axis axis = gapZ > gapX ? Axis::X : Axis::Z;
    write_refined_point(context, player, direct, reference, axis, outX, outZ, x, z);
}

// player_adjust_point_near @0C0C8DCC: halves along x when the player is farther from the point than the ball is,
// or the ball is beyond the record's distance limit; along z otherwise.
void adjust_point_near(uint32_t ai, uint32_t outX, uint32_t outZ, ContextPointer context, float x, float z) {
    GuestFrame frame(48);   // six registers, four floats, pr and the world record kept at frame[0]
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    store<uint32_t>(frame[0], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float ballDistance = guarded_distance(x - load<float>(ball + kBallX), z - load<float>(ball + kBallZ));
    const float playerDistance =
        guarded_distance(x - load<float>(player + kPlayerX), z - load<float>(player + kPlayerZ));
    const uint32_t direct = direct_heading(context, player, x, z);
    const uint32_t reference = load<uint32_t>(ai + kAiReferenceHeading);
    const bool alongX = playerDistance > ballDistance || ballDistance > load<float>(ai + kAiDistanceLimit);
    write_refined_point(context, player, direct, reference, alongX ? Axis::X : Axis::Z, outX, outZ, x, z);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C8930, player_adjust_point_angle, game::player::adjust_point_angle)
VS2_GAME_FUNCTION(0x0C0C8C68, player_adjust_point_clamp, game::player::adjust_point_marked)
VS2_GAME_FUNCTION(0x0C0C8DCC, player_adjust_point_near, game::player::adjust_point_near)
