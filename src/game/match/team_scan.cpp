// Scans over a team's members for one inside a cone ahead of a player.
//
// The controller keeps the team records from +0x4C; a team lists its members
// as the index range [+0x08, +0x2C] into the controller's player table
// (+0xC4). Each player points (+0xD00) to a second record whose +0x94 float
// is its distance (from the player being tested, as the callers set it up)
// and whose heading player_get_angle16_biased reads. A member qualifies when
// it is not the asking player, its distance lies in (near, far], its bearing
// is within a quarter turn of `heading`, and its sideways offset
// (distance * sin(bearing difference)) is not beyond `max_offset`.
//
// The nearest-member search measures plain distance on the pitch instead (player x at +0x470, z at +0x478).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kAngle16Biased = 0x0C0E4EEC;    // player_get_angle16_biased(record)
constexpr uint32_t kTeamTable = 0x4C, kPlayerTable = 0xC4;
constexpr uint32_t kFirstMember = 0x08, kLastMember = 0x2C;
constexpr uint32_t kLinkedRecord = 0xD00, kDistance = 0x94;
constexpr uint32_t kPlayerIndex = 0x0C;            // s8 in the asking player's record
constexpr uint32_t kQuarterTurn = 0x3FFF;

struct Cone {
    uint32_t heading;
    float nearest, farthest, max_offset;
};

// Whether member `index` is inside the cone; its linked record goes to *linkedOut.
bool test_member(ContextPointer context, uint32_t asker, int32_t index, const Cone& cone, uint32_t* linkedOut) {
    const uint32_t player = load<uint32_t>(context.address + kPlayerTable + 4 * static_cast<uint32_t>(index));
    const uint32_t linked = load<uint32_t>(player + kLinkedRecord);
    *linkedOut = linked;
    if (index == load<int8_t>(asker + kPlayerIndex)) return false;
    if (!(load<float>(linked + kDistance) > cone.nearest)) return false;
    if (load<float>(linked + kDistance) > cone.farthest) return false;

    const uint32_t angle = call_game<uint32_t>(kAngle16Biased, linked);
    const int32_t difference = static_cast<int16_t>(angle - cone.heading);
    const uint32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    if (static_cast<int32_t>(magnitude) >= static_cast<int32_t>(kQuarterTurn)) return false;

    const float offset = math::fsca_sin_cos(static_cast<uint32_t>(difference) & 0xFFFF).sin *
                         load<float>(linked + kDistance);
    if (offset > cone.max_offset) return false;
    return true;
}

uint32_t team_of(ContextPointer context, uint32_t team) {
    return load<uint32_t>(context.address + kTeamTable + 4 * team);
}

}  // namespace

// team_any_in_cone: 1 when any member of `team` is inside the cone, else 0.
int32_t team_any_in_cone(ContextPointer context, uint32_t asker, uint32_t team, uint32_t heading, float near_limit,
                         float far_limit, float max_offset) {
    const Cone cone{heading, near_limit, far_limit, max_offset};
    // Saved r10..r13, fr13..fr15, pr and 24 bytes of locals.
    GuestFrame frame(56);
    const uint32_t record = team_of(context, team);
    for (int32_t i = load<int32_t>(record + kFirstMember); !(i > load<int32_t>(record + kLastMember)); ++i) {
        uint32_t linked;
        if (test_member(context, asker, i, cone, &linked)) return 1;
    }
    return 0;
}

// team_nearest_in_cone: the linked record of the nearest member inside the cone
// (strictly nearer than 1000 and than any earlier one), or 0.
uint32_t team_nearest_in_cone(ContextPointer context, uint32_t asker, uint32_t team, uint32_t heading, float near_limit,
                              float far_limit, float max_offset) {
    const Cone cone{heading, near_limit, far_limit, max_offset};
    constexpr float kNoneDistance = 1000.0f;
    // Saved r9..r13, fr12..fr15, pr and 24 bytes of locals.
    GuestFrame frame(64);
    const uint32_t record = team_of(context, team);
    float best = kNoneDistance;
    uint32_t nearest = 0;
    for (int32_t i = load<int32_t>(record + kFirstMember); !(i > load<int32_t>(record + kLastMember)); ++i) {
        uint32_t linked;
        if (!test_member(context, asker, i, cone, &linked)) continue;
        if (best > load<float>(linked + kDistance)) {
            best = load<float>(linked + kDistance);
            nearest = linked;
        }
    }
    return nearest;
}

// team_nearest_member_excluding: the index of the member of team `team` nearest to (x, z) - by squared distance on
// the pitch, strictly below 1e6 and below every earlier one - from the team's +0x04 index plus the signed offset byte
// (the sixth argument) to its last member (+0x2C). Skipped are the players whose linked record has the byte +0x0F
// equal to 1, and the excluded indices: `first` and `second` always, `third` when it or the fifth argument
// `fourth` is not -2, `fourth` when it is not -2 (the original has one loop for each of the three cases). Without a
// candidate the team's last member is returned.
int32_t team_nearest_member_excluding(ContextPointer context, uint32_t team, int32_t first, int32_t second,
                                      int32_t third, float x, float z) {
    constexpr uint32_t kStartMember = 0x04, kLinkedByte = 0x0F;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr int32_t kNone = -2;
    constexpr int8_t kSkipped = 1;
    constexpr float kFarAway = 1000000.0f;
    const int32_t fourth = stack_argument<int32_t>(0);
    const int32_t startOffset = stack_argument<int8_t>(1);
    const bool testThird = fourth != kNone || third != kNone;
    const bool testFourth = fourth != kNone;

    const uint32_t record = team_of(context, team);
    const auto player = [&](int32_t index) {
        return load<uint32_t>(context.address + kPlayerTable + 4 * static_cast<uint32_t>(index));
    };
    const int32_t start = static_cast<int32_t>(static_cast<uint32_t>(startOffset) +
                                               load<uint32_t>(record + kStartMember));
    const int32_t last = load<int32_t>(record + kLastMember);
    float best = kFarAway;
    int32_t nearest = kNone;
    for (int32_t i = start; !(i > last); ++i) {
        if (load<int8_t>(load<uint32_t>(player(i) + kLinkedRecord) + kLinkedByte) == kSkipped) continue;
        if (i == first || i == second || (testThird && i == third) || (testFourth && i == fourth)) continue;
        const uint32_t candidate = player(i);
        const float dx = x - load<float>(candidate + kPlayerX);
        const float dz = z - load<float>(candidate + kPlayerZ);
        const float distance = dx * dx + dz * dz;
        if (best > distance) {
            best = distance;
            nearest = i;
        }
    }
    if (nearest == kNone) nearest = load<int32_t>(record + kLastMember);
    return nearest;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E4C8A, team_any_in_cone, game::match::team_any_in_cone)
VS2_GAME_FUNCTION(0x0C0E4D5C, team_nearest_in_cone, game::match::team_nearest_in_cone)
VS2_GAME_FUNCTION(0x0C0E1C2E, team_nearest_member_excluding, game::match::team_nearest_member_excluding)
