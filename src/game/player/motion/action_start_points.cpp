// The two points a player is given when a team action starts (player_reset_and_pair_all runs this for every player
// of both teams): a main point (AI record +464/+468) from his role and his team's formation tables, and a second
// point (+456/+460) at a role-dependent distance from it along the team's heading (+88).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTableByteAsFloat = 0x0C0C96EA;   // player_table_byte_as_float(kind, row, column) -> float
constexpr uint32_t kClampOffset = 0x0C0C9992;        // player_clamp_offset(ai, x, z) -> float
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;        // math_polar_offset16(angle, &x, &z, base x, base z, radius)

// Player and AI record.
constexpr uint32_t kPlayerNumber = 12;    // s8
constexpr uint32_t kPlayerTeam = 14;      // s8
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiRoleDefault = 17, kAiRoleFixed = 19;   // s8: the role, picked by the team's byte +124
constexpr uint32_t kAiMainX = 464, kAiMainZ = 468, kAiSecondX = 456, kAiSecondZ = 460;

// Team record.
constexpr uint32_t kTeamScale = 52;                  // float: the formation tables' unit
constexpr uint32_t kTeamModeAhead = 60, kTeamModeBehind = 61;   // s8, chosen by comparing x with a limit
constexpr uint32_t kTeamLineA = 64, kTeamLineB = 68, kTeamDepth = 76;   // floats
constexpr uint32_t kTeamHeading = 88;                // word: binary angle
constexpr uint32_t kTeamFixedRoles = 124;            // s8
constexpr uint32_t kTeamStyle = 128;                 // s8: 5 swaps roles 19 and 20 for row 31
constexpr uint32_t kTeamFormation = 284;             // s8: the row of the role tables
constexpr uint32_t kTeamFirstNamed = 792, kTeamSecondNamed = 796;   // words: player numbers
constexpr uint32_t kTeamMarkA = 800, kTeamMarkB = 804;              // words: player numbers, set here

// Role tables: per formation a row of ten role bytes; a player whose role is in the row takes that entry's point,
// an (s8 z, s8 x) pair in formation units.
constexpr uint32_t kOwnRoles = 0x0C16DC5C, kOwnRoleRowBytes = 12, kOwnPoints = 0x0C16DD7A;
constexpr uint32_t kOtherRoles = 0x0C16DCF8, kOtherRoleRowBytes = 10, kOtherPoints = 0x0C16DD8E;
constexpr uint32_t kRoleEntries = 10;

constexpr int8_t kModeLimit = 2;
constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // the game's 1e-7 (0x33D6BF94)
constexpr float kNamedDepthFactor = 0x1.333332p-2f;      // 0.3 as the game stores it (0x3E999999)
constexpr float kNearCentre = 0x1.319998p+3f;            // 9.55 as the game stores it (0x4118CCCC)

// The first entry of the formation's row that equals `role` (zero entries never match); kRoleEntries if none.
uint32_t find_role(uint32_t row, int32_t role) {
    uint8_t entry = 0;
    for (; entry < kRoleEntries; ++entry) {
        const uint32_t value = load<uint8_t>(row + entry);
        if (value != 0 && static_cast<int32_t>(value) == role) break;
    }
    return entry;
}

}  // namespace

// player_set_action_start_points(action player, player): players of the action player's team (+8) and the others use different
// tables; the action team's two named players (+792/+796) have fixed places. A main point beyond the team's limit
// (mode byte 2) is pulled back to the team's depth (+76) times a factor, and a player outside the action team's
// named pair whose point is within 9.55 of the centre is moved out to 9.55 times the depth.
void set_action_start_points(uint32_t actionPlayer, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;  // r8..r13, fr12..fr15, pr and 12 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = match.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t formation = load<int8_t>(team + kTeamFormation);
    const bool fixedRoles = load<int8_t>(team + kTeamFixedRoles) != 0;
    const int32_t role = load<int8_t>(ai + (fixedRoles ? kAiRoleFixed : kAiRoleDefault));
    const uint32_t pointX = frame[kLocalX], pointZ = frame[kLocalZ];  // the point being built
    const auto table_float = [&](int32_t kind, int32_t row, int32_t column) {
        return load<float>(team + kTeamScale) * call_game<float>(kTableByteAsFloat, kind, row, column);
    };
    // The row of the first table call: style 5 teams use row 31 for roles 19 and 20 (and, for the action team,
    // column 4 instead of 3).
    const bool swappedRow = load<int8_t>(team + kTeamStyle) == 5 && (role == 19 || role == 20);
    const int32_t firstRow = swappedRow ? 31 : role;
    // x limited to factor * depth when the team's mode byte for that side says so (the original's 0 + f * d).
    const auto limit_x = [&](float factor) {
        const float limit = factor * load<float>(team + kTeamDepth) + 0.0f;
        const bool ahead = load<float>(pointX) > limit;
        if (load<int8_t>(team + (ahead ? kTeamModeAhead : kTeamModeBehind)) == kModeLimit) {
            store<float>(pointX, factor * load<float>(team + kTeamDepth) + 0.0f);
        }
    };
    const auto table_point = [&](uint32_t points, uint32_t entry) {
        const uint32_t pair = points + 2 * entry;
        store<float>(pointX, load<float>(team + kTeamScale) * static_cast<float>(load<int8_t>(pair + 1)));
        store<float>(pointZ, load<float>(team + kTeamScale) * static_cast<float>(load<int8_t>(pair)));
    };

    float radius;
    const int32_t number = load<int8_t>(player + kPlayerNumber);
    if (load<int8_t>(player + kPlayerTeam) == static_cast<int32_t>(load<uint8_t>(actionPlayer + 8))) {
        if (load<uint32_t>(team + kTeamFirstNamed) == static_cast<uint32_t>(number)) {
            store<float>(pointX, load<float>(team + kTeamDepth) * kNamedDepthFactor);
            store<float>(pointZ, load<float>(team + kTeamLineA) * 0.25f);
            radius = 12.0f;
        } else if (load<uint32_t>(team + kTeamSecondNamed) == static_cast<uint32_t>(number)) {
            store<float>(pointX, load<float>(team + kTeamDepth) * kNamedDepthFactor);
            store<float>(pointZ, load<float>(team + kTeamLineB) * 2.5f);
            radius = 8.0f;
        } else {
            const uint32_t entry = find_role(kOwnRoles + kOwnRoleRowBytes * formation, role);
            radius = 2.0f;
            if (entry < kRoleEntries) {
                table_point(kOwnPoints, entry);
                // Entries 3/8 and 4/9 also record the player as the team's first / second marked player.
                const auto mark = [&](uint32_t field) {
                    store<int32_t>(team + field, load<int8_t>(player + kPlayerNumber));
                };
                switch (entry) {
                    case 3:
                        radius = 8.0f;
                        mark(kTeamMarkA);
                        break;
                    case 4:
                        radius = 8.0f;
                        mark(kTeamMarkB);
                        break;
                    case 8:
                        radius = 12.0f;
                        mark(kTeamMarkA);
                        break;
                    case 9:
                        radius = 12.0f;
                        mark(kTeamMarkB);
                        break;
                    case 1:
                    case 2: radius = 6.0f; break;
                    default: radius = 2.0f; break;
                }
            } else {
                store<float>(pointX, table_float(0, firstRow, swappedRow ? 4 : 3));
                store<float>(pointZ, table_float(1, role, 3));
                limit_x(1.0f);
            }
        }
    } else {
        const uint32_t entry = find_role(kOtherRoles + kOtherRoleRowBytes * formation, role);
        if (entry < kRoleEntries) {
            table_point(kOtherPoints, entry);
            if (entry <= 2) {
                radius = 0.5f;
            } else if (entry <= 4) {
                radius = 8.0f;
            } else if (entry <= 7) {
                radius = 2.0f;
            } else {
                radius = 4.0f;
            }
        } else {
            store<float>(pointX, table_float(2, firstRow, 3));
            const float tableZ = table_float(3, role, 3);
            store<float>(pointZ, tableZ);
            const float offset = call_game<float>(kClampOffset, ai, load<float>(pointX), tableZ);
            store<float>(pointZ, load<float>(pointZ) - offset);
            radius = 4.0f;
            limit_x(4.0f);
        }
    }

    const uint32_t actionTeam = match.team(load<uint8_t>(actionPlayer + 8));
    const uint32_t numberNow = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    if (load<uint32_t>(actionTeam + kTeamFirstNamed) != numberNow &&
        load<uint32_t>(actionTeam + kTeamSecondNamed) != numberNow) {
        const float dx = 0.0f - load<float>(pointX);
        const float dz = 0.0f - load<float>(pointZ);
        const float squared = dx * dx + dz * dz;
        const float distance = kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
        if (kNearCentre > distance) store<float>(pointX, kNearCentre * load<float>(team + kTeamDepth) + 0.0f);
    }
    store<float>(ai + kAiMainX, load<float>(pointX));
    store<float>(ai + kAiMainZ, load<float>(pointZ));
    call_game(kPolarOffset, load<uint32_t>(team + kTeamHeading), pointX, pointZ, load<float>(pointX),
              load<float>(pointZ), radius);
    store<float>(ai + kAiSecondX, load<float>(pointX));
    store<float>(ai + kAiSecondZ, load<float>(pointZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EF36A, player_set_action_start_points, game::player::set_action_start_points)
