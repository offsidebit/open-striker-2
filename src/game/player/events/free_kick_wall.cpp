// The defending team's wall at a free kick. The scan record of a set piece names the defending team (+9) and the
// ball's spot; when the spot is close enough to that team's goal, the wall is put 9.15 from the ball on the line
// toward the goal, made wide enough to hide both posts (as seen from the ball), and filled from the team's formation
// table: two players for a narrow wall, up to five for a wide one, each moved to its spot and locked in the scan
// record's slot table. One wall player is remembered in +335. When the team's state byte is 3, two further players
// get the actions 8 and 7 (their target points come from player_action_event_offset); a player who is blocked or
// already used is replaced by the nearest free outfield player.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTanU16 = 0x0C027970;              // math_tan_u16(angle) -> float
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;       // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kActionEventOffset = 0x0C0F2A02;   // player_action_event_offset(scan, action, &x, &z)
constexpr uint32_t kMoveRoleToPoint = 0x0C0F43B6;     // player_copy_vel_from_track(scan, point, role) -> player index
constexpr uint32_t kReassignBlocked = 0x0C0F54A6;     // team_reassign_blocked_slots(scan, team, count, players*)

// The formation tables of the wall: 13 rows of 9 role bytes each, one table per side flag of the team (see
// kTeamSideFlag). Bytes 0 and 1 are the roles of a two-player wall, bytes 3, 2, 4, 5 and 6 those of the five spots
// of a wide wall (centre first), bytes 7 and 8 the roles given the actions 8 and 7.
constexpr uint32_t kWallRolesFlagClear = 0x0C16E0A8;
constexpr uint32_t kWallRolesFlagSet = 0x0C16E11D;
constexpr uint32_t kWallRoleRowSize = 9;
constexpr uint32_t kRowTwoPlayerWall = 0;   // two bytes
constexpr uint32_t kRowWideWall[] = {3, 2, 4, 5, 6};
constexpr uint32_t kRowExtraRoles[] = {7, 8};

// Fields of the match context (r14).
constexpr uint32_t kContextTeams = 76;     // words: team records
constexpr uint32_t kContextPlayers = 196;  // words: player records

// Fields of the scan record.
constexpr uint32_t kScanDefendingTeam = 9;     // u8: index into the context's teams
constexpr uint32_t kScanBallX = 28, kScanBallZ = 32;   // floats: the spot of the kick
constexpr uint32_t kScanGoalDistance = 44;     // float: distance from the spot to the attacking team's target
constexpr uint32_t kScanWallHalfWidth = 48;    // float
constexpr uint32_t kScanWallX = 52, kScanWallZ = 56;   // floats: centre of the wall
constexpr uint32_t kScanWallHeading = 68;      // s16: direction from the defended goal to the ball
constexpr uint32_t kScanPointX = 148;          // floats, one per wall spot
constexpr uint32_t kScanPointZ = 192;          // floats, one per wall spot
constexpr uint32_t kScanSlotAction = 236;      // words, one per team slot: action code given to that slot
constexpr uint32_t kScanSlotLocked = 280;      // words, one per team slot: 1 = keeps its place
constexpr uint32_t kScanWallEndSlot = 335;     // s8: team slot of one end player of the wall, -2 = none

// Fields of the defending team's record.
constexpr uint32_t kTeamIndex = 0;             // s8: its own index, passed to team_reassign_blocked_slots
constexpr uint32_t kTeamPlayers = 4;           // words: player index of each slot
constexpr uint32_t kTeamFirstOutfield = 8;     // word: player index of slot 1
constexpr uint32_t kTeamLastPlayer = 44;       // word: player index of slot 10
constexpr uint32_t kTeamSideFlag = 58;         // s8 at +58 (positive z) and +59 (otherwise)
constexpr uint32_t kTeamState = 60;            // s8 at +60 (wall beyond the line depth) and +61 (otherwise)
constexpr uint32_t kTeamDepthScale = 72;       // float
constexpr uint32_t kTeamDepthBase = 76;        // float
constexpr uint32_t kTeamWallRow = 284;         // s8: row of the wall formation tables
constexpr uint32_t kTeamRoleSlot = 347;        // s8 per role: the team slot that plays it
constexpr uint32_t kTeamGoalX = 744, kTeamGoalZ = 748;   // floats: the goal the team defends

// Fields of a player record and of its point record.
constexpr uint32_t kPlayerTeamSlot = 13;       // s8
constexpr uint32_t kPlayerPoint = 3328;        // word: the point record
constexpr uint32_t kPointTeamSlot = 8;         // word
constexpr uint32_t kPointBlocked = 15;         // s8: 1 = the player cannot be used
constexpr uint32_t kPointX = 464, kPointZ = 468;   // floats

// The original's frame: the offsets after its prologue. Several words serve two purposes, one per part of the
// function. The rewrite writes every word where the original does, loop counters included.
constexpr uint32_t kLocalCounter = 0;          // word: loop counter; 2 (the number of extra roles) in the last part
constexpr uint32_t kLocalFlagSet = 4;          // word: the side flag was set (1) or clear (0); then a loop counter
constexpr uint32_t kLocalParity = 8;           // word: which side of the wall a wide spot is on; then an address
constexpr uint32_t kLocalRoleRow = 12;         // word: address of the formation row; then an address
constexpr uint32_t kLocalPolarX = 16, kLocalPolarZ = 20;   // floats: results of math_polar_offset16
constexpr uint32_t kLocalFlagClear = 24;       // word: the side flag was clear; then the extra role being resolved
constexpr uint32_t kLocalPickedAddress = 28;   // word: address of kLocalPicked
constexpr uint32_t kLocalWallAddress = 32;     // word: address of kLocalWallPlayers
constexpr uint32_t kLocalBestPlayer = 36;      // word: nearest free player found, -2 = none
constexpr uint32_t kLocalActionZ = 40;         // 2 floats: target points of the actions 8 and 7
constexpr uint32_t kLocalActionX = 48;         // 2 floats
constexpr uint32_t kLocalPicked = 56;          // 2 words: players settled for the actions, -2 = not yet
constexpr uint32_t kLocalActionPlayer = 64;    // 2 words: player index chosen for each action
constexpr uint32_t kLocalSpotUsed = 72;        // 5 bytes: wide spot taken; then its index in kLocalWallPlayers
constexpr uint32_t kLocalActionPoint = 72;     // 2 words (later): point record of each action's first choice
constexpr uint32_t kLocalWallPlayers = 80;     // 5 words: player indices of the wall
constexpr uint32_t kLocalWallPoints = 100;     // 5 words: their point records
constexpr uint32_t kLocalAngles = 120;         // 2 words: directions to the posts, then the two wall directions

constexpr float kMaxWallDistance = 70.0f;
constexpr float kWallDistance = 9.15f;                   // game value 9.15 (0x41126666)
constexpr float kPostZ = 0x1.e47aep+1f;                  // game value 3.785 (0x40723D70)
constexpr float kNegativePostZ = -0x1.e47aep+1f;         // game value -3.785 (0xC0723D70)
constexpr float kWideWallHalfWidth = 0.76f;              // 0x3F428F5C: beyond it the wall gets up to five players
constexpr float kPlayerSpacing = 0.76f;                  // 0x3F428F5C
constexpr float kHalfSpacing = 0.38f;                    // 0x3EC28F5C
constexpr float kMinusHalfSpacing = -0.38f;              // 0xBEC28F5C
constexpr float kNearGoalTwoPlayers = 35.0f;
constexpr float kNearGoalWide = 30.0f;
constexpr float kDepthScaleFactor = 5.0f;
constexpr float kDepthBaseFactor = 0x1.208f5cp+5f;       // game value 36.07 (0x421047AE)
constexpr float kNoDistance = 500.0f;
constexpr float kTinySquared = 0x1.ad7f28p-24f;          // game value 9.9999994e-08 (0x33D6BF94)
constexpr uint32_t kHalfTurn = 32768, kQuarterTurn = 16383, kThreeQuarterTurn = 49153;
constexpr uint32_t kTwoPlayerWall = 2, kWideWallSpots = 5, kExtraRoles = 2;
constexpr int32_t kExtraActions[] = {8, 7};
constexpr int8_t kNoSlot = -2;
constexpr int32_t kNoPlayer = -2;
constexpr int8_t kBlocked = 1;
constexpr int8_t kStateExtraDefenders = 3;
constexpr uint32_t kSet = 1;

// What every step works on: the scan record, the defending team, the match context and the original's frame.
struct Wall {
    uint32_t scan;
    uint32_t team;
    ContextPointer context;
    const GuestFrame& frame;

    uint32_t local(uint32_t offset) const { return frame[offset]; }
    void store_local(uint32_t offset, uint32_t value) const { store<uint32_t>(frame[offset], value); }
    uint32_t load_local(uint32_t offset) const { return load<uint32_t>(frame[offset]); }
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
    return call_game<float>(kTanU16, static_cast<int32_t>(static_cast<int16_t>(half)));
}

// Centre of the wall: 9.15 from the ball toward the defended goal. Also starts the wall-end slot as "none".
void place_wall_centre(const Wall& wall) {
    store<int8_t>(wall.scan + kScanWallEndSlot, kNoSlot);
    const float goalZ = load<float>(wall.team + kTeamGoalZ);
    const float fromGoalZ = load<float>(wall.scan + kScanBallZ) - goalZ;
    const float goalX = load<float>(wall.team + kTeamGoalX);
    const float fromGoalX = load<float>(wall.scan + kScanBallX) - goalX;
    const int32_t heading = context_angle(wall.context, fromGoalX, fromGoalZ);
    store<int16_t>(wall.scan + kScanWallHeading, static_cast<int16_t>(heading));

    const int32_t towardGoal = load<int16_t>(wall.scan + kScanWallHeading) + static_cast<int32_t>(kHalfTurn);
    call_game<void>(kPolarOffset16, static_cast<uint32_t>(towardGoal) & 0xFFFF, wall.local(kLocalPolarX),
                    wall.local(kLocalPolarZ), load<float>(wall.scan + kScanBallX), load<float>(wall.scan + kScanBallZ),
                    kWallDistance);
    store<float>(wall.scan + kScanWallX, load<float>(wall.local(kLocalPolarX)));
    store<float>(wall.scan + kScanWallZ, load<float>(wall.local(kLocalPolarZ)));
}

// Half-width of the wall: the angle between the posts (at z = +-3.785 on the goal's x, whatever the goal's z) seen
// from the ball, carried to the wall's distance. Then the two directions along the wall, a quarter turn either side
// of the heading, replace the post directions in the frame.
void measure_wall(const Wall& wall) {
    const float toGoalX = load<float>(wall.team + kTeamGoalX) - load<float>(wall.scan + kScanBallX);
    const int32_t toPost = context_angle(wall.context, toGoalX, -load<float>(wall.scan + kScanBallZ) + kPostZ);
    store<uint32_t>(wall.local(kLocalAngles), static_cast<uint16_t>(toPost));
    wall.store_local(kLocalCounter, wall.local(kLocalAngles + 4));
    int32_t toOtherPost;
    {
        // The original keeps the address of its second angle word pushed during the call.
        PushedWords pushed{wall.local(kLocalAngles + 4)};
        const float toGoalX2 = load<float>(wall.team + kTeamGoalX) - load<float>(wall.scan + kScanBallX);
        toOtherPost = context_angle(wall.context, toGoalX2, -load<float>(wall.scan + kScanBallZ) + kNegativePostZ);
    }
    store<uint32_t>(wall.local(kLocalAngles + 4), static_cast<uint16_t>(toOtherPost));

    const int32_t spread =
        static_cast<int16_t>(wall.load_local(kLocalAngles + 4) - wall.load_local(kLocalAngles));
    // |tan| * 9.15: the tangent is taken a second time for the value kept.
    float halfWidth;
    if (0.0f > half_angle_tangent(spread) * kWallDistance) {
        halfWidth = -(half_angle_tangent(spread) * kWallDistance);
    } else {
        halfWidth = half_angle_tangent(spread) * kWallDistance;
    }
    store<float>(wall.scan + kScanWallHalfWidth, halfWidth);

    const int32_t heading = load<int16_t>(wall.scan + kScanWallHeading);
    wall.store_local(kLocalAngles, (static_cast<uint32_t>(heading) + kQuarterTurn) & 0xFFFF);
    const int32_t headingAgain = load<int16_t>(wall.scan + kScanWallHeading);
    store<uint32_t>(wall.load_local(kLocalCounter), (static_cast<uint32_t>(headingAgain) + kThreeQuarterTurn) & 0xFFFF);
}

// Marks the wall's player `index` (of kLocalWallPlayers) as locked in its slot and keeps its point record.
void lock_wall_player(const Wall& wall, uint32_t index) {
    const uint32_t player = wall.load_local(kLocalWallPlayers + 4 * index);
    const uint32_t point = player_point(wall.context, player);
    wall.store_local(kLocalWallPoints + 4 * index, point);
    store<uint32_t>(wall.scan + kScanSlotLocked + 4 * load<uint32_t>(point + kPointTeamSlot), kSet);
}

uint32_t move_role_to_point(const Wall& wall, int32_t point, uint32_t row, uint32_t role) {
    return call_game<uint32_t>(kMoveRoleToPoint, wall.scan, point, static_cast<uint32_t>(load<uint8_t>(row + role)));
}

void reassign_blocked(const Wall& wall, int32_t count) {
    call_game<void>(kReassignBlocked, wall.scan, static_cast<int32_t>(load<int8_t>(wall.team + kTeamIndex)), count,
                    wall.local(kLocalWallPlayers));
}

// The wall-end slot of a two-player wall: the player whose z side (by the team's side flags) matches the wall's.
void choose_end_of_two(const Wall& wall) {
    const int8_t wallSide = team_pair_byte(wall.team, kTeamSideFlag, load<float>(wall.scan + kScanWallZ) > 0.0f);
    const uint32_t second = wall.load_local(kLocalWallPoints + 4);
    const uint32_t first = wall.load_local(kLocalWallPoints);
    const bool firstFurther = load<float>(first + kPointZ) > load<float>(second + kPointZ);
    const int8_t pointSide = team_pair_byte(wall.team, kTeamSideFlag, firstFurther);
    const uint32_t chosen = pointSide == wallSide ? wall.load_local(kLocalWallPoints)
                                                  : wall.load_local(kLocalWallPoints + 4);
    store<uint8_t>(wall.scan + kScanWallEndSlot, static_cast<uint8_t>(load<uint32_t>(chosen + kPointTeamSlot)));
}

// Two players, 0.38 either side of the centre. Returns the number of wall players.
int32_t build_two_player_wall(const Wall& wall, uint32_t row) {
    wall.store_local(kLocalCounter, 0);
    uint32_t offset = 0;
    do {
        const uint32_t direction = load<uint32_t>(wall.local(kLocalAngles) + offset);
        call_game<void>(kPolarOffset16, direction, wall.local(kLocalPolarX), wall.local(kLocalPolarZ),
                        load<float>(wall.scan + kScanWallX), load<float>(wall.scan + kScanWallZ), kHalfSpacing);
        store<float>(wall.scan + kScanPointX + offset, load<float>(wall.local(kLocalPolarX)));
        store<float>(wall.scan + kScanPointZ + offset, load<float>(wall.local(kLocalPolarZ)));
        offset += 4;
        wall.store_local(kLocalCounter, offset);
    } while (offset < 4 * kTwoPlayerWall);

    wall.store_local(kLocalCounter, wall.local(kLocalWallPlayers));
    {
        PushedWords pushed{wall.local(kLocalWallPlayers)};   // kept across the call by the original
        wall.store_local(kLocalWallPlayers, move_role_to_point(wall, 0, row, kRowTwoPlayerWall));
    }
    wall.store_local(kLocalWallPlayers + 4, move_role_to_point(wall, 1, row, kRowTwoPlayerWall + 1));
    reassign_blocked(wall, static_cast<int32_t>(kTwoPlayerWall));

    for (uint32_t index = 0; index < kTwoPlayerWall; ++index) lock_wall_player(wall, index);

    if (kNearGoalTwoPlayers > load<float>(wall.scan + kScanGoalDistance)) choose_end_of_two(wall);
    return static_cast<int32_t>(kTwoPlayerWall);
}

// Spot positions of a wide wall: the centre, then alternately one side and the other, 0.76 further out every second
// spot. A spot whose inner edge lies beyond the half-width is left out, but only on the side the side flag names.
void lay_out_wide_spots(const Wall& wall, bool flagSet) {
    float offset = 0.0f;
    wall.store_local(kLocalCounter, 0);
    const uint32_t flagClear = wall.load_local(kLocalFlagSet) == 0 ? 1 : 0;
    wall.store_local(kLocalFlagClear, flagClear);
    for (uint32_t spot = 0; static_cast<int32_t>(spot) < static_cast<int32_t>(kWideWallSpots);) {
        store<uint8_t>(wall.local(kLocalSpotUsed) + spot, 0);
        if (spot == 0) {
            store<float>(wall.local(kLocalPolarX), load<float>(wall.scan + kScanWallX));
            store<float>(wall.local(kLocalPolarZ), load<float>(wall.scan + kScanWallZ));
        } else {
            const uint32_t parity = (spot + 1) & 1;
            wall.store_local(kLocalParity, parity);
            if (parity == 0) offset = offset + kPlayerSpacing;
            if (offset + kMinusHalfSpacing > load<float>(wall.scan + kScanWallHalfWidth)) {
                const bool leaveOut = (parity == 0 && flagSet) || (parity == 1 && flagClear != 0);
                if (leaveOut) {
                    ++spot;
                    wall.store_local(kLocalCounter, spot);
                    continue;
                }
            }
            const uint32_t direction = wall.load_local(kLocalAngles + 4 * parity);
            call_game<void>(kPolarOffset16, direction, wall.local(kLocalPolarX), wall.local(kLocalPolarZ),
                            load<float>(wall.scan + kScanWallX), load<float>(wall.scan + kScanWallZ), offset);
        }
        store<float>(wall.scan + kScanPointX + 4 * spot, load<float>(wall.local(kLocalPolarX)));
        store<float>(wall.scan + kScanPointZ + 4 * spot, load<float>(wall.local(kLocalPolarZ)));
        store<uint8_t>(wall.local(kLocalSpotUsed) + spot, static_cast<uint8_t>(kSet));
        ++spot;
        wall.store_local(kLocalCounter, spot);
    }
}

// The wall-end slot of a wide wall: the outer used spot on the side named by the side flag (spot 3, else 1, when it
// is clear; spot 4, else 2, when it is set).
void choose_end_of_wide(const Wall& wall) {
    const auto spot_index = [&](uint32_t spot) { return load<int8_t>(wall.local(kLocalSpotUsed) + spot); };
    const auto store_end = [&](uint32_t spot) {
        const uint32_t point = wall.load_local(kLocalWallPoints + 4 * signed_index(spot_index(spot)));
        store<uint8_t>(wall.scan + kScanWallEndSlot, static_cast<uint8_t>(load<uint32_t>(point + kPointTeamSlot)));
    };
    const uint32_t outer = wall.load_local(kLocalFlagSet) == 0 ? 3 : 4;
    const uint32_t inner = outer - 2;
    if (spot_index(outer) != 0) {
        store_end(outer);
    } else if (spot_index(inner) != 0) {
        store_end(inner);
    }
}

// Up to five players, one per spot laid out. Returns the number of wall players.
int32_t build_wide_wall(const Wall& wall, uint32_t row, bool flagSet) {
    lay_out_wide_spots(wall, flagSet);

    // Each used spot gets the player of its role; its byte becomes the player's index in the wall list (spot 0,
    // when used, is always index 0).
    int32_t count = 0;
    if (load<int8_t>(wall.local(kLocalSpotUsed)) != 0) {
        store<uint8_t>(wall.local(kLocalSpotUsed), 0);
        const uint32_t player = move_role_to_point(wall, 0, row, kRowWideWall[0]);
        ++count;
        wall.store_local(kLocalWallPlayers, player);
    }
    for (uint32_t spot = 1; spot < kWideWallSpots; ++spot) {
        if (load<int8_t>(wall.local(kLocalSpotUsed) + spot) == 0) continue;
        const uint32_t entry = wall.local(kLocalWallPlayers) + 4 * static_cast<uint32_t>(count);
        store<uint8_t>(wall.local(kLocalSpotUsed) + spot, static_cast<uint8_t>(count));
        uint32_t player;
        {
            PushedWords pushed{entry};   // the original keeps the list entry's address pushed across the call
            player = move_role_to_point(wall, static_cast<int32_t>(spot), row, kRowWideWall[spot]);
        }
        ++count;
        store<uint32_t>(entry, player);
    }
    reassign_blocked(wall, count);

    if (count > 0) {
        int32_t index = 0;
        do {
            lock_wall_player(wall, static_cast<uint32_t>(index));
            ++index;
        } while (index < count);
    }

    if (count > 1 && kNearGoalWide > load<float>(wall.scan + kScanGoalDistance)) choose_end_of_wide(wall);
    return count;
}

// Whether `player` is one of the first `count` words at `list`.
bool listed(uint32_t list, int32_t count, uint32_t player) {
    bool found = false;
    int32_t index = 0;
    do {
        if (load<uint32_t>(list + 4 * static_cast<uint32_t>(index)) == player) found = true;
        ++index;
    } while (index < count);
    return found;
}

// The nearest outfield player to the target point of extra role `role` who is neither blocked, already picked for
// an action, nor in the wall; -2 when there is none nearer than 500. It becomes the role's player.
void find_replacement(const Wall& wall, uint32_t role, int32_t wallCount) {
    wall.store_local(kLocalBestPlayer, static_cast<uint32_t>(kNoPlayer));
    wall.store_local(kLocalParity, wall.local(kLocalActionX + 4 * role));
    wall.store_local(kLocalRoleRow, wall.local(kLocalActionZ + 4 * role));
    float bestDistance = kNoDistance;
    for (uint32_t candidate = load<uint32_t>(wall.team + kTeamFirstOutfield);
         !(static_cast<int32_t>(candidate) > load<int32_t>(wall.team + kTeamLastPlayer)); ++candidate) {
        const uint32_t point = player_point(wall.context, candidate);
        const float pointX = load<float>(point + kPointX);
        const float dx = load<float>(wall.local(kLocalActionX + 4 * role)) - pointX;
        const float pointZ = load<float>(point + kPointZ);
        const float dz = load<float>(wall.local(kLocalActionZ + 4 * role)) - pointZ;
        const float squared = dx * dx + dz * dz;
        // The original computes the same sum again from the frame words before the root.
        const float distance = kTinySquared > squared ? 0.0f : std::sqrt(squared);

        bool excluded = false;
        wall.store_local(kLocalFlagSet, 0);
        for (uint32_t other = 0;;) {
            if (load<uint32_t>(wall.local(kLocalPicked) + 4 * other) == candidate) excluded = true;
            ++other;
            wall.store_local(kLocalFlagSet, other);
            if (static_cast<int32_t>(other) >= static_cast<int32_t>(wall.load_local(kLocalCounter))) break;
        }
        wall.store_local(kLocalFlagSet, 0);
        if (wallCount > 0) {
            for (int32_t member = 0;;) {
                if (load<uint32_t>(wall.local(kLocalWallPlayers) + 4 * static_cast<uint32_t>(member)) == candidate) {
                    excluded = true;
                }
                ++member;
                wall.store_local(kLocalFlagSet, static_cast<uint32_t>(member));
                if (member >= wallCount) break;
            }
        }

        if (load<int8_t>(point + kPointBlocked) == kBlocked) continue;
        if (excluded) continue;
        if (bestDistance > distance) {
            bestDistance = distance;
            wall.store_local(kLocalBestPlayer, candidate);
        }
    }
    wall.store_local(kLocalActionPlayer + 4 * role, wall.load_local(kLocalBestPlayer));
}

// The player for extra role `role`: its first choice, unless blocked, already picked or in the wall.
void settle_extra_role(const Wall& wall, uint32_t role, int32_t wallCount) {
    const uint32_t chosen = wall.local(kLocalActionPlayer + 4 * role);
    bool used = listed(wall.local(kLocalPicked), static_cast<int32_t>(wall.load_local(kLocalCounter)),
                       load<uint32_t>(chosen));
    if (wallCount > 0 && listed(wall.local(kLocalWallPlayers), wallCount, load<uint32_t>(chosen))) used = true;
    const uint32_t point = wall.load_local(kLocalActionPoint + 4 * role);
    if (load<int8_t>(point + kPointBlocked) == kBlocked || used) find_replacement(wall, role, wallCount);
    wall.store_local(kLocalPicked + 4 * role, load<uint32_t>(chosen));
}

// With the team in state 3 (chosen by the wall's depth), the roles of row bytes 7 and 8 get the actions 8 and 7.
void assign_extra_defenders(const Wall& wall, int32_t wallCount) {
    wall.store_local(kLocalCounter, kExtraRoles);
    const bool flagSet = team_pair_byte(wall.team, kTeamSideFlag, load<float>(wall.scan + kScanBallZ) > 0.0f) != 0;
    const uint32_t row = wall_role_row(wall.team, flagSet);
    for (uint32_t role = 0; role < kExtraRoles; ++role) {
        const uint32_t slotEntry = wall.team + kTeamRoleSlot + load<uint8_t>(row + kRowExtraRoles[role]);
        const uint32_t slot = signed_index(load<int8_t>(slotEntry));
        wall.store_local(kLocalActionPlayer + 4 * role, load<uint32_t>(wall.team + kTeamPlayers + 4 * slot));
    }
    for (uint32_t role = 0; role < kExtraRoles; ++role) {
        call_game<void>(kActionEventOffset, wall.scan, kExtraActions[role], wall.local(kLocalActionX + 4 * role),
                        wall.local(kLocalActionZ + 4 * role));
    }
    uint32_t role = 0;
    do {
        const uint32_t point = player_point(wall.context, wall.load_local(kLocalActionPlayer + 4 * role));
        ++role;
        wall.store_local(kLocalActionPoint + 4 * (role - 1), point);
        wall.store_local(kLocalPicked + 4 * (role - 1), static_cast<uint32_t>(kNoPlayer));
    } while (static_cast<int32_t>(role) < static_cast<int32_t>(wall.load_local(kLocalCounter)));

    wall.store_local(kLocalFlagClear, 0);
    wall.store_local(kLocalPickedAddress, wall.local(kLocalPicked));
    wall.store_local(kLocalWallAddress, wall.local(kLocalWallPlayers));
    for (uint32_t extra = 0; static_cast<int32_t>(extra) < static_cast<int32_t>(wall.load_local(kLocalCounter));) {
        settle_extra_role(wall, extra, wallCount);
        ++extra;
        wall.store_local(kLocalFlagClear, extra);
    }

    for (uint32_t extra = 0; extra < kExtraRoles; ++extra) {
        const uint32_t player = player_record(wall.context, wall.load_local(kLocalActionPlayer + 4 * extra));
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
    GuestFrame frame(168);   // 6 registers, 3 floats and pr, plus 128 bytes of locals
    const uint32_t team =
        load<uint32_t>(context.address + kContextTeams + 4 * load<uint8_t>(scan + kScanDefendingTeam));
    const Wall wall{scan, team, context, frame};
    if (load<float>(scan + kScanGoalDistance) > kMaxWallDistance) return;

    place_wall_centre(wall);
    measure_wall(wall);

    const bool flagSet = team_pair_byte(team, kTeamSideFlag, load<float>(scan + kScanBallZ) > 0.0f) != 0;
    wall.store_local(kLocalFlagSet, flagSet ? kSet : 0);
    const uint32_t row = wall_role_row(team, flagSet);
    wall.store_local(kLocalRoleRow, row);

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
