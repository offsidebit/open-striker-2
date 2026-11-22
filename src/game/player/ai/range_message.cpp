// AI range test for a message (tentative name from the original analysis: ai_range_check_msg). The target is the
// player that the team record of `player`'s side designates (team +776 indexes the context's player table). For
// message code 275 the point must lie within 1.5 of the target; for other codes the target's profile must be in
// state 1 with its side owning the ball, the world entry must be of kind 17, and the segment test decides.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kWorldOwner = 14504;       // word: side that owns the ball
constexpr uint32_t kWorldEntry = 15496;       // word: entry pointer (kind byte +17)
constexpr uint32_t kTeamTarget = 776;         // word: index into the player table

constexpr uint32_t kPlayerSide = 12;          // s8
constexpr uint32_t kPlayerTeam = 15;          // s8
constexpr uint32_t kPlayerHandle = 44;        // word passed to the segment test
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kProfileStateRecord = 628;  // pointer; its byte +24 is a state
constexpr uint32_t kRecordState = 24;
constexpr uint32_t kEntryKind = 17;
constexpr uint32_t kPointX = 0, kPointZ = 8;
constexpr uint32_t kMessageCode = 2;          // u16 in the message

constexpr uint32_t kSegmentTest = 0x0C1099AA;  // math_point_in_view_band(handle, x, z, refX, refZ, a, b, c)

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

// Distance from (x, z) deltas, 0 when the square is below kTinySquare.
float planar_length(float dx, float dz) {
    const float dzSquare = dz * dz;
    const float square = dx * dx + dzSquare;
    return kTinySquare > square ? 0.0f : std::sqrt(square);
}

}  // namespace

// ai_message_in_range @0C067B0E: 1 when the message `message` is in range of the point `point` (x +0, z +8) for `player`.
int32_t message_in_range(uint32_t /*unused*/, uint32_t player, uint32_t point, uint32_t message,
                         ContextPointer context) {
    constexpr uint32_t kCodeNear = 275;
    constexpr float kNearRange = 1.5f;
    constexpr float kMargin = -0x1.333332p-2f;   // game value -0.299999982 (0xBE999999)
    constexpr float kMinimum = 0x1.999998p-3f;   // game value 0.199999988 (0x3E4CCCCC)
    constexpr float kSpread = 0x1.333332p-1f;    // game value 0.599999964 (0x3F199999)
    const uint32_t ctx = context.address;
    GuestFrame frame(20);  // two saved registers, one float, the return address and one local word

    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    const uint32_t target = load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(team + kTeamTarget));
    const uint32_t profile = load<uint32_t>(target + kPlayerProfile);

    if (load<uint16_t>(message + kMessageCode) == kCodeNear) {
        const float dx = load<float>(point + kPointX) - load<float>(target + kPlayerX);
        const float dz = load<float>(point + kPointZ) - load<float>(target + kPlayerZ);
        return planar_length(dx, dz) > kNearRange ? 0 : 1;
    }

    if (load<uint8_t>(load<uint32_t>(profile + kProfileStateRecord) + kRecordState) != 1) return 0;
    if (load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner) != load<int8_t>(target + kPlayerSide)) {
        return 0;
    }
    const float dx = load<float>(point + kPointX) - load<float>(player + kPlayerX);
    const float dz = load<float>(point + kPointZ) - load<float>(player + kPlayerZ);
    const float distance = planar_length(dx, dz);
    const uint32_t entry = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldEntry);
    if (load<uint8_t>(entry + kEntryKind) != 17) return 0;
    if (!(distance + kMargin > kMinimum)) return 0;
    return call_game<int32_t>(kSegmentTest, load<uint32_t>(player + kPlayerHandle), load<float>(target + kPlayerX),
                              load<float>(target + kPlayerZ), load<float>(player + kPlayerX),
                              load<float>(player + kPlayerZ), kMinimum, distance + kMargin, kSpread);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C067B0E, ai_message_in_range, game::player::message_in_range)
