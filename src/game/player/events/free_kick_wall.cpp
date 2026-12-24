// The defending team's wall at a free kick. The scan record of a set piece names the defending team (+9) and the
// ball's spot; when the spot is close enough to that team's goal, the wall is put 9.15 from the ball on the line
// toward the goal, made wide enough to hide both posts (as seen from the ball), and filled from the team's formation
// table: two players for a narrow wall, up to five for a wide one, each moved to its spot and locked in the scan
// record's slot table. One wall player is remembered in +335. When the team's state byte is 3, two further players
// get the actions 8 and 7 (their target points come from player_action_event_offset); a player who is blocked or
// already used is replaced by the nearest free outfield player.
#include <algorithm>
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

// The formation tables of the wall: 13 rows of 9 role bytes each, one table per side flag of the team (see
// kTeamSideFlag). Bytes 0 and 1 are the roles of a two-player wall, bytes 3, 2, 4, 5 and 6 those of the five spots
// of a wide wall (centre first), bytes 7 and 8 the roles given the actions 8 and 7.
constexpr uint32_t kWallRolesFlagClear = 0x0C16E0A8;
constexpr uint32_t kWallRolesFlagSet = 0x0C16E11D;
constexpr uint32_t kWallRoleRowSize = 9;
constexpr uint32_t kRowTwoPlayerWall = 0;  // two bytes
constexpr uint32_t kRowWideWall[] = {3, 2, 4, 5, 6};
constexpr uint32_t kRowExtraRoles[] = {7, 8};

// Fields of the match context (r14).
constexpr uint32_t kContextTeams = 76;  // words: team records
constexpr uint32_t kContextPlayers = 196;  // words: player records

// Fields of the scan record.
constexpr uint32_t kScanDefendingTeam = 9;  // u8: index into the context's teams
constexpr uint32_t kScanBallX = 28, kScanBallZ = 32;  // floats: the spot of the kick
constexpr uint32_t kScanGoalDistance = 44;  // float: distance from the spot to the attacking team's target
constexpr uint32_t kScanWallHalfWidth = 48;  // float
constexpr uint32_t kScanWallX = 52, kScanWallZ = 56;  // floats: centre of the wall
constexpr uint32_t kScanWallHeading = 68;  // s16: direction from the defended goal to the ball
constexpr uint32_t kScanPointX = 148;  // floats, one per wall spot
constexpr uint32_t kScanPointZ = 192;  // floats, one per wall spot
constexpr uint32_t kScanSlotAction = 236;  // words, one per team slot: action code given to that slot
constexpr uint32_t kScanSlotLocked = 280;  // words, one per team slot: 1 = keeps its place
constexpr uint32_t kScanWallEndSlot = 335;  // s8: team slot of one end player of the wall, -2 = none

// Fields of the defending team's record.
constexpr uint32_t kTeamIndex = 0;  // s8: its own index, passed to team_reassign_blocked_slots
constexpr uint32_t kTeamPlayers = 4;  // words: player index of each slot
constexpr uint32_t kTeamFirstOutfield = 8;  // word: player index of slot 1
constexpr uint32_t kTeamLastPlayer = 44;  // word: player index of slot 10
constexpr uint32_t kTeamSideFlag = 58;  // s8 at +58 (positive z) and +59 (otherwise)
constexpr uint32_t kTeamState = 60;  // s8 at +60 (wall beyond the line depth) and +61 (otherwise)
constexpr uint32_t kTeamDepthScale = 72;  // float
constexpr uint32_t kTeamDepthBase = 76;  // float
constexpr uint32_t kTeamWallRow = 284;  // s8: row of the wall formation tables
constexpr uint32_t kTeamRoleSlot = 347;  // s8 per role: the team slot that plays it
constexpr uint32_t kTeamGoalX = 744, kTeamGoalZ = 748;  // floats: the goal the team defends

// Fields of a player record and of its point record.
constexpr uint32_t kPlayerTeamSlot = 13;  // s8
constexpr uint32_t kPlayerPoint = 3328;  // word: the point record
constexpr uint32_t kPointTeamSlot = 8;  // word
constexpr uint32_t kPointBlocked = 15;  // s8: 1 = the player cannot be used
constexpr uint32_t kPointX = 464, kPointZ = 468;  // floats

constexpr float kMaxWallDistance = 70.0f;
constexpr float kWallDistance = 9.15f;  // game value 9.15 (0x41126666)
constexpr float kPostZ = 0x1.e47aep+1f;  // game value 3.785 (0x40723D70)
constexpr float kNegativePostZ = -0x1.e47aep+1f;  // game value -3.785 (0xC0723D70)
constexpr float kWideWallHalfWidth = 0.76f;  // 0x3F428F5C: beyond it the wall gets up to five players
constexpr float kPlayerSpacing = 0.76f;  // 0x3F428F5C
constexpr float kHalfSpacing = 0.38f;  // 0x3EC28F5C
constexpr float kMinusHalfSpacing = -0.38f;  // 0xBEC28F5C
constexpr float kNearGoalTwoPlayers = 35.0f;
constexpr float kNearGoalWide = 30.0f;
constexpr float kDepthScaleFactor = 5.0f;
constexpr float kDepthBaseFactor = 0x1.208f5cp+5f;  // game value 36.07 (0x421047AE)
constexpr float kNoDistance = 500.0f;
constexpr float kTinySquared = 0x1.ad7f28p-24f;  // game value 9.9999994e-08 (0x33D6BF94)
constexpr uint32_t kHalfTurn = 32768, kQuarterTurn = 16383, kThreeQuarterTurn = 49153;
constexpr uint32_t kTwoPlayerWall = 2, kWideWallSpots = 5, kExtraRoles = 2;
constexpr int32_t kExtraActions[] = {8, 7};
constexpr int8_t kNoSlot = -2;
constexpr int32_t kNoPlayer = -2;
constexpr int8_t kBlocked = 1;
constexpr int8_t kStateExtraDefenders = 3;
constexpr uint32_t kSet = 1;

// What every step works on and what the steps have found so far.
struct Wall {
    uint32_t scan;           // the scan record
    uint32_t team;           // the defending team
    ContextPointer context;
    uint32_t along[2] = {};  // the two directions along the wall
    bool used[5] = {};       // the wide wall's spots that get a player
    int32_t member[5] = {};  // the index in `players` of each such spot
    PlayerNumbers players = {};  // player numbers of the wall
    uint32_t points[5] = {}; // their point records
    float actionX[2] = {}, actionZ[2] = {};         // target points of the extra roles
    int32_t actionPlayer[2] = {};                   // the player of each extra role
    int32_t picked[2] = {kNoPlayer, kNoPlayer};     // those already settled
};

uint32_t player_record(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kContextPlayers + 4 * index);
}

uint32_t player_point(ContextPointer context, uint32_t index) {
    return load<uint32_t>(player_record(context, index) + kPlayerPoint);
}

// The team's byte at +58 or +59 (+60 or +61): the first when `first` holds.
int8_t team_pair_byte(uint32_t team, uint32_t offset, bool first) {
    return load<int8_t>(team + offset + (first ? 0 : 1));
}

// The team's row of the formation table its side flag selects.
uint32_t wall_role_row(uint32_t team, bool flagSet) {
    const uint32_t table = flagSet ? kWallRolesFlagSet : kWallRolesFlagClear;
    return table + signed_index(load<int8_t>(team + kTeamWallRow)) * kWallRoleRowSize;
}

// tan of half the 16-bit angle `spread` (its magnitude, halved the way signed division by two rounds).
float half_angle_tangent(int32_t spread) {
    const int32_t magnitude = static_cast<int32_t>(static_cast<uint32_t>(spread >= 0 ? spread : -spread) & 0xFFFF);
    const int32_t half = (magnitude + (0 > magnitude ? 1 : 0)) >> 1;
    return call::math_tan_u16(static_cast<int32_t>(static_cast<int16_t>(half)));
}

// Centre of the wall: 9.15 from the ball toward the defended goal. Also starts the wall-end slot as "none".
void place_wall_centre(Wall& wall) {
    store<int8_t>(wall.scan + kScanWallEndSlot, kNoSlot);
    const float goalZ = load<float>(wall.team + kTeamGoalZ);
    const float fromGoalZ = load<float>(wall.scan + kScanBallZ) - goalZ;
    const float goalX = load<float>(wall.team + kTeamGoalX);
    const float fromGoalX = load<float>(wall.scan + kScanBallX) - goalX;
    const int32_t heading = call::math_atan2_fixed(fromGoalX, fromGoalZ);
    store<int16_t>(wall.scan + kScanWallHeading, static_cast<int16_t>(heading));

    const int32_t towardGoal = load<int16_t>(wall.scan + kScanWallHeading) + static_cast<int32_t>(kHalfTurn);
    float x = 0.0f, z = 0.0f;
    call::math_polar_offset16(static_cast<uint32_t>(towardGoal) & 0xFFFF, x, z, load<float>(wall.scan + kScanBallX), load<float>(wall.scan + kScanBallZ),
                    kWallDistance);
    store<float>(wall.scan + kScanWallX, x);
    store<float>(wall.scan + kScanWallZ, z);
}

// Half-width of the wall: the angle between the posts (at z = +-3.785 on the goal's x, whatever the goal's z) seen
// from the ball, carried to the wall's distance. Then the two directions along the wall, a quarter turn either side
// of the heading, are kept.
void measure_wall(Wall& wall) {
    const float toGoalX = load<float>(wall.team + kTeamGoalX) - load<float>(wall.scan + kScanBallX);
    const int32_t toPost = call::math_atan2_fixed(toGoalX, -load<float>(wall.scan + kScanBallZ) + kPostZ);
    const float toGoalX2 = load<float>(wall.team + kTeamGoalX) - load<float>(wall.scan + kScanBallX);
    const int32_t toOtherPost =
        call::math_atan2_fixed(toGoalX2, -load<float>(wall.scan + kScanBallZ) + kNegativePostZ);

    const int32_t spread = static_cast<int16_t>(toOtherPost - toPost);
    // |tan| * 9.15: the tangent is taken a second time for the value kept.
    float halfWidth;
    if (0.0f > half_angle_tangent(spread) * kWallDistance) {
        halfWidth = -(half_angle_tangent(spread) * kWallDistance);
    } else {
        halfWidth = half_angle_tangent(spread) * kWallDistance;
    }
    store<float>(wall.scan + kScanWallHalfWidth, halfWidth);

    const int32_t heading = load<int16_t>(wall.scan + kScanWallHeading);
    wall.along[0] = (static_cast<uint32_t>(heading) + kQuarterTurn) & 0xFFFF;
    wall.along[1] = (static_cast<uint32_t>(heading) + kThreeQuarterTurn) & 0xFFFF;
}

// Marks the wall's player `index` as locked in its slot and keeps its point record.
void lock_wall_player(Wall& wall, uint32_t index) {
    const uint32_t player = static_cast<uint32_t>(wall.players.number[index]);
    const uint32_t point = player_point(wall.context, player);
    wall.points[index] = point;
    store<uint32_t>(wall.scan + kScanSlotLocked + 4 * load<uint32_t>(point + kPointTeamSlot), kSet);
}

uint32_t move_role_to_point(Wall& wall, int32_t point, uint32_t row, uint32_t role) {
    return static_cast<uint32_t>(call::player_copy_vel_from_track(wall.scan, point,
                                                                  static_cast<uint32_t>(load<uint8_t>(row + role))));
}

void reassign_blocked(Wall& wall, int32_t count) {
    call::team_reassign_blocked_slots(wall.scan, static_cast<int32_t>(load<int8_t>(wall.team + kTeamIndex)), count,
                                      wall.players);
}

// The wall-end slot of a two-player wall: the player whose z side (by the team's side flags) matches the wall's.
void choose_end_of_two(Wall& wall) {
    const int8_t wallSide = team_pair_byte(wall.team, kTeamSideFlag, load<float>(wall.scan + kScanWallZ) > 0.0f);
    const uint32_t first = wall.points[0], second = wall.points[1];
    const bool firstFurther = load<float>(first + kPointZ) > load<float>(second + kPointZ);
    const int8_t pointSide = team_pair_byte(wall.team, kTeamSideFlag, firstFurther);
    const uint32_t chosen = pointSide == wallSide ? first : second;
    store<uint8_t>(wall.scan + kScanWallEndSlot, static_cast<uint8_t>(load<uint32_t>(chosen + kPointTeamSlot)));
}

// Two players, 0.38 either side of the centre. Returns the number of wall players.
int32_t build_two_player_wall(Wall& wall, uint32_t row) {
    for (uint32_t spot = 0; spot < kTwoPlayerWall; ++spot) {
        float x = 0.0f, z = 0.0f;
        call::math_polar_offset16(wall.along[spot], x, z, load<float>(wall.scan + kScanWallX),
                                  load<float>(wall.scan + kScanWallZ), kHalfSpacing);
        store<float>(wall.scan + kScanPointX + 4 * spot, x);
        store<float>(wall.scan + kScanPointZ + 4 * spot, z);
    }
    wall.players.number[0] = static_cast<int32_t>(move_role_to_point(wall, 0, row, kRowTwoPlayerWall));
    wall.players.number[1] = static_cast<int32_t>(move_role_to_point(wall, 1, row, kRowTwoPlayerWall + 1));
    reassign_blocked(wall, static_cast<int32_t>(kTwoPlayerWall));

    for (uint32_t index = 0; index < kTwoPlayerWall; ++index) lock_wall_player(wall, index);

    if (kNearGoalTwoPlayers > load<float>(wall.scan + kScanGoalDistance)) choose_end_of_two(wall);
    return static_cast<int32_t>(kTwoPlayerWall);
}

// Spot positions of a wide wall: the centre, then alternately one side and the other, 0.76 further out every second
// spot. A spot whose inner edge lies beyond the half-width is left out, but only on the side the side flag names.
void lay_out_wide_spots(Wall& wall, bool flagSet) {
    float offset = 0.0f;
    for (uint32_t spot = 0; spot < kWideWallSpots; ++spot) {
        float x = load<float>(wall.scan + kScanWallX), z = load<float>(wall.scan + kScanWallZ);
        if (spot != 0) {
            const uint32_t side = (spot + 1) & 1;
            if (side == 0) offset = offset + kPlayerSpacing;
            if (offset + kMinusHalfSpacing > load<float>(wall.scan + kScanWallHalfWidth) && (side == 0) == flagSet)
                continue;
            const float centreX = x, centreZ = z;
            call::math_polar_offset16(wall.along[side], x, z, centreX, centreZ, offset);
        }
        store<float>(wall.scan + kScanPointX + 4 * spot, x);
        store<float>(wall.scan + kScanPointZ + 4 * spot, z);
        wall.used[spot] = true;
    }
}

// The wall-end slot of a wide wall: the outer used spot on the side named by the side flag (spot 3, else 1, when it
// is clear; spot 4, else 2, when it is set).
void choose_end_of_wide(const Wall& wall, bool flagSet) {
    const uint32_t outer = flagSet ? 4 : 3;
    // A spot whose player is the first of the list does not count.
    for (const uint32_t spot : {outer, outer - 2}) {
        if (wall.member[spot] == 0) continue;
        const uint32_t point = wall.points[wall.member[spot]];
        store<uint8_t>(wall.scan + kScanWallEndSlot, static_cast<uint8_t>(load<uint32_t>(point + kPointTeamSlot)));
        return;
    }
}

// Up to five players, one per spot laid out. Returns the number of wall players.
int32_t build_wide_wall(Wall& wall, uint32_t row, bool flagSet) {
    lay_out_wide_spots(wall, flagSet);

    // Each used spot gets the player of its role.
    int32_t count = 0;
    for (uint32_t spot = 0; spot < kWideWallSpots; ++spot) {
        if (!wall.used[spot]) continue;
        wall.member[spot] = count;
        wall.players.number[count++] =
            static_cast<int32_t>(move_role_to_point(wall, static_cast<int32_t>(spot), row, kRowWideWall[spot]));
    }
    reassign_blocked(wall, count);
    for (int32_t index = 0; index < count; ++index) lock_wall_player(wall, static_cast<uint32_t>(index));

    if (count > 1 && kNearGoalWide > load<float>(wall.scan + kScanGoalDistance)) choose_end_of_wide(wall, flagSet);
    return count;
}

// Whether `player` is already picked for an action or one of the wall's `wallCount` players.
bool taken(const Wall& wall, int32_t wallCount, int32_t player) {
    const int32_t* members = wall.players.number;
    return wall.picked[0] == player || wall.picked[1] == player ||
           std::find(members, members + wallCount, player) != members + wallCount;
}

// The nearest outfield player to the target point of extra role `role` who is neither blocked, already picked for
// an action, nor in the wall; -2 when there is none nearer than 500. It becomes the role's player.
void find_replacement(Wall& wall, uint32_t role, int32_t wallCount) {
    int32_t best = kNoPlayer;
    float bestDistance = kNoDistance;
    for (int32_t candidate = load<int32_t>(wall.team + kTeamFirstOutfield);
         candidate <= load<int32_t>(wall.team + kTeamLastPlayer); ++candidate) {
        const uint32_t point = player_point(wall.context, static_cast<uint32_t>(candidate));
        const float dx = wall.actionX[role] - load<float>(point + kPointX);
        const float dz = wall.actionZ[role] - load<float>(point + kPointZ);
        const float squared = dx * dx + dz * dz;
        const float distance = kTinySquared > squared ? 0.0f : std::sqrt(squared);
        if (load<int8_t>(point + kPointBlocked) == kBlocked || taken(wall, wallCount, candidate)) continue;
        if (bestDistance > distance) {
            bestDistance = distance;
            best = candidate;
        }
    }
    wall.actionPlayer[role] = best;
}

// With the team in state 3 (chosen by the wall's depth), the roles of row bytes 7 and 8 get the actions 8 and 7.
void assign_extra_defenders(Wall& wall, int32_t wallCount) {
    const bool flagSet = team_pair_byte(wall.team, kTeamSideFlag, load<float>(wall.scan + kScanBallZ) > 0.0f) != 0;
    const uint32_t row = wall_role_row(wall.team, flagSet);
    for (uint32_t role = 0; role < kExtraRoles; ++role) {
        const uint32_t slotEntry = wall.team + kTeamRoleSlot + load<uint8_t>(row + kRowExtraRoles[role]);
        const uint32_t slot = signed_index(load<int8_t>(slotEntry));
        wall.actionPlayer[role] = load<int32_t>(wall.team + kTeamPlayers + 4 * slot);
    }
    for (uint32_t role = 0; role < kExtraRoles; ++role) {
        call::player_action_event_offset(wall.scan, kExtraActions[role], wall.actionX[role], wall.actionZ[role]);
    }
    // Each role keeps its first choice, unless that player is blocked, already picked or in the wall.
    for (uint32_t role = 0; role < kExtraRoles; ++role) {
        const uint32_t point = player_point(wall.context, static_cast<uint32_t>(wall.actionPlayer[role]));
        if (load<int8_t>(point + kPointBlocked) == kBlocked || taken(wall, wallCount, wall.actionPlayer[role]))
            find_replacement(wall, role, wallCount);
        wall.picked[role] = wall.actionPlayer[role];
    }

    for (uint32_t extra = 0; extra < kExtraRoles; ++extra) {
        const uint32_t player = player_record(wall.context, static_cast<uint32_t>(wall.actionPlayer[extra]));
        const uint32_t slot = signed_index(load<int8_t>(player + kPlayerTeamSlot));
        store<uint32_t>(wall.scan + kScanSlotAction + 4 * slot, static_cast<uint32_t>(kExtraActions[extra]));
    }
}

}  // namespace

// set_piece_form_wall @0C0F3B20: see the file comment. Nothing is done when the spot is more than 70 from the
// attacking team's target. The wall has two players when its half-width is at most 0.76, else up to five; the extra
// defenders are only assigned when the team's state byte (+60 when the wall lies beyond 5 * depth scale + 36.07 *
// depth base, else +61) is 3. What the side flags (+58/+59), the state and the actions 8 and 7 mean is not known.
void set_piece_form_wall(uint32_t scan, ContextPointer context) {
    const uint32_t team =
        load<uint32_t>(context.address + kContextTeams + 4 * load<uint8_t>(scan + kScanDefendingTeam));
    Wall wall{scan, team, context};
    if (load<float>(scan + kScanGoalDistance) > kMaxWallDistance) return;

    place_wall_centre(wall);
    measure_wall(wall);

    const bool flagSet = team_pair_byte(team, kTeamSideFlag, load<float>(scan + kScanBallZ) > 0.0f) != 0;
    const uint32_t row = wall_role_row(team, flagSet);

    int32_t wallCount;
    if (load<float>(scan + kScanWallHalfWidth) > kWideWallHalfWidth) {
        wallCount = build_wide_wall(wall, row, flagSet);
    } else {
        wallCount = build_two_player_wall(wall, row);
    }

    float depthLine = load<float>(team + kTeamDepthScale) * kDepthScaleFactor;
    depthLine = kDepthBaseFactor * load<float>(team + kTeamDepthBase) + depthLine;
    const bool beyondLine = load<float>(scan + kScanWallX) > depthLine;
    if (team_pair_byte(team, kTeamState, beyondLine) != kStateExtraDefenders) return;
    assign_extra_defenders(wall, wallCount);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F3B20, set_piece_form_wall, game::player::set_piece_form_wall)
