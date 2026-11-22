// The events a side queues for its active-slot player and for the player the ball record names: a state 7 or 9
// event for the active player, a code 1 point for a team-mate found by the probe at the world point, and a code 10
// point for the ball's player chosen among three goal-side points by the largest turn away from the active player.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kQueueBLead = 0x0C071C10;     // match_queue_b_lead(world, 0, &height) -> > 0 with a lead entry
constexpr uint32_t kEnqueueEvent9 = 0x0C105C8E;  // player_enqueue_event9(number)
constexpr uint32_t kQueue2Push = 0x0C104CD0;     // player_event_queue2_push(number, state)
constexpr uint32_t kFindSlotByProbe = 0x0C105BD6;  // player_find_slot_by_probe(player, x, z) -> number or -2
constexpr uint32_t kPushValues = 0x0C104E0E;     // player_event_queue2_push_values(number, code, x, z)
constexpr uint32_t kExtentBand = 0x0C100456;     // player_extent_band(team, distance) -> 0..3

// Match context.
constexpr uint32_t kCtxBall = 20;                // pointer: the ball record
constexpr uint32_t kCtxSideRecords = 84;         // two pointers, one per side
constexpr uint32_t kSideRecordHold = 157;        // s8: non-zero keeps the holder's side quiet
// Ball record.
constexpr uint32_t kBallFlags = 124;             // u8
constexpr uint32_t kBallKind = 125;              // u8
constexpr uint32_t kBallX = 116, kBallZ = 120;   // floats
constexpr uint32_t kBallPlayer = 126;            // s8: player number
// Team record.
constexpr uint32_t kTeamNumber = 4;              // word: compared with the match state's owner
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;  // s8 modes, chosen by an x against a line
constexpr uint32_t kLaneWidths = 64;             // two floats
constexpr uint32_t kDirection = 72;              // float: +1 or -1, the direction the team attacks
constexpr uint32_t kActiveSlot = 776;            // word: player number
// Player record.
constexpr uint32_t kPlayerNumber = 12;           // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
// Match state and world.
constexpr uint32_t kStateOwner = 80, kStateMarked = 224;  // words: player numbers
constexpr uint32_t kWorldFlag = 14680;           // s8
constexpr uint32_t kWorldPointX = 14684, kWorldPointZ = 14688;  // floats

constexpr int32_t kNone = -2;
constexpr uint32_t kFlagsTracked = 0x12;
constexpr int32_t kStateLead = 7, kCodeProbe = 1, kCodeGoalSide = 10;
constexpr uint8_t kKindLeadA = 4, kKindLeadB = 10, kKindProbe = 11, kKindLead = 12;
constexpr int8_t kModeThree = 3;
const float kLeadHeight = 0x1.999998p-1f;     // 0.8 (0x3F4CCCCC)
constexpr float kAheadLine = 41.5f;           // 0x42260000
const float kGoalSideX = 0x1.a23332p+5f;      // 52.275 (0x42511999)
const float kNearX = 0x1.208f5cp+5f;          // 36.07 (0x421047AE)
const float kWidthScale = 0x1.be1478p+1f;     // 3.485 (0x405F0A3C)

}  // namespace

// For side `side`:
//  * nothing happens when the match state's owner (+80) is the team's number (+4) and the side record's hold byte
//    (+157) is set;
//  * the active-slot player (+776) gets a state 7 event when the ball kind is 4 or 10 with the world flag set or a
//    lead entry higher than 0.8 (match_queue_b_lead), or with kind 12, or with another kind than 11 and a clear world
//    flag - otherwise player_enqueue_event9;
//  * when that player is not the state's marked one (+224) and the ball kind is 11 or the world flag is set, the
//    team-mate player_find_slot_by_probe picks at the world point gets that point with code 1;
//  * with the ball in the team's extent band 0 and its flags 0x12 set, the ball record's player (+126) gets code 10
//    with one of three points - (52.275, 3.485 x lane width 1), (52.275, 3.485 x lane width 0) and (52.275 in mode 3,
//    else 36.07, the ball's z) along the team's direction - the one whose direction from that player turns farthest
//    from its direction to the active player (the first of equals).
void team_queue_target_events(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 80;  // r8-r13, pr and 52 bytes of locals
    constexpr uint32_t kLocalHeight = 8;  // float filled by match_queue_b_lead
    constexpr uint32_t kLocalTurns = 16;  // three words: the turn of each candidate point
    constexpr uint32_t kCandidates = 3;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t sideIndex = side & 0xFF;
    const uint32_t team = ctx.team(static_cast<int32_t>(sideIndex));
    const uint32_t active = ctx.player(load<int32_t>(team + kActiveSlot));
    const auto ballKind = [&] { return load<uint8_t>(load<uint32_t>(context.address + kCtxBall) + kBallKind); };
    const auto worldFlagSet = [&] { return load<int8_t>(ctx.world() + kWorldFlag) == 1; };
    const auto activeNumber = [&] { return static_cast<int32_t>(load<int8_t>(active + kPlayerNumber)); };

    if (load<uint32_t>(ctx.state() + kStateOwner) == load<uint32_t>(team + kTeamNumber)) {
        const uint32_t sideRecord = load<uint32_t>(context.address + kCtxSideRecords + 4 * sideIndex);
        if (load<int8_t>(sideRecord + kSideRecordHold) != 0) return;
    }

    bool lead;
    const uint8_t kind = ballKind();
    if (kind == kKindLeadA || kind == kKindLeadB) {
        const uint32_t world = ctx.world();
        lead = load<int8_t>(world + kWorldFlag) == 1 ||
               (call_game<int32_t>(kQueueBLead, world, 0, frame[kLocalHeight]) > 0 &&
                load<float>(frame[kLocalHeight]) > kLeadHeight);
    } else if (ballKind() == kKindLead) {
        lead = true;
    } else {
        lead = ballKind() != kKindProbe && !worldFlagSet();
    }
    if (lead)
        call_game(kQueue2Push, activeNumber(), kStateLead);
    else
        call_game(kEnqueueEvent9, activeNumber());

    if (load<int32_t>(ctx.state() + kStateMarked) != activeNumber() && (ballKind() == kKindProbe || worldFlagSet())) {
        const uint32_t world = ctx.world();
        const int32_t mate = call_game<int32_t>(kFindSlotByProbe, active, load<float>(world + kWorldPointX),
                                                load<float>(world + kWorldPointZ));
        if (mate != kNone) {
            const uint32_t worldAgain = ctx.world();
            call_game(kPushValues, mate, kCodeProbe, load<float>(worldAgain + kWorldPointX),
                      load<float>(worldAgain + kWorldPointZ));
        }
    }

    const uint32_t ballNow = load<uint32_t>(context.address + kCtxBall);
    if (call_game<int32_t>(kExtentBand, team, load<float>(ballNow + kBallX)) != 0) return;
    if ((load<uint8_t>(load<uint32_t>(context.address + kCtxBall) + kBallFlags) & kFlagsTracked) == 0) return;

    const uint32_t record = load<uint32_t>(context.address + kCtxBall);
    const int32_t number = load<int8_t>(record + kBallPlayer);
    const uint32_t receiver = ctx.player(number);
    const float direction = load<float>(team + kDirection);
    const bool ahead = load<float>(record + kBallX) > direction * kAheadLine;
    const int8_t mode = load<int8_t>(team + (ahead ? kModeAhead : kModeBehind));
    float pointX[kCandidates], pointZ[kCandidates];
    pointZ[0] = load<float>(team + kLaneWidths + 4) * kWidthScale;
    pointX[0] = load<float>(team + kDirection) * kGoalSideX;
    pointZ[1] = load<float>(team + kLaneWidths) * kWidthScale;
    pointX[1] = pointX[0];
    pointZ[2] = load<float>(load<uint32_t>(context.address + kCtxBall) + kBallZ);
    pointX[2] = mode == kModeThree ? pointX[0] : load<float>(team + kDirection) * kNearX;

    const auto angleTo = [&](float dx, float dz) {
        return static_cast<int16_t>(context_angle(context.address, dx, dz));
    };
    const float activeDx = load<float>(active + kPlayerX) - load<float>(receiver + kPlayerX);
    const float activeDz = load<float>(active + kPlayerZ) - load<float>(receiver + kPlayerZ);
    const uint32_t towardsActive = static_cast<uint16_t>(angleTo(activeDx, activeDz));
    for (uint32_t i = 0; i < kCandidates; ++i) {
        // The turn's destination is pushed across the calls; the original evaluates the angle twice, once for the
        // sign of the turn and once for its value.
        const PushedWords saved{frame[kLocalTurns + 4 * i]};
        const auto turn = [&] {
            const float dx = pointX[i] - load<float>(receiver + kPlayerX);
            const float dz = pointZ[i] - load<float>(receiver + kPlayerZ);
            return static_cast<int16_t>(angleTo(dx, dz) - towardsActive);
        };
        int32_t magnitude;
        if (turn() >= 0)
            magnitude = turn();
        else
            magnitude = -turn();
        store<uint32_t>(load<uint32_t>(saved[0]), static_cast<uint16_t>(magnitude));
    }

    const auto turnOf = [&](uint32_t i) { return load<int32_t>(frame[kLocalTurns + 4 * i]); };
    uint32_t best;
    if (turnOf(0) >= turnOf(1))
        best = turnOf(0) >= turnOf(2) ? 0 : 2;
    else
        best = turnOf(1) >= turnOf(2) ? 1 : 2;
    call_game(kPushValues, number, kCodeGoalSide, pointX[best], pointZ[best]);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1056E8, team_queue_target_events, game::player::team_queue_target_events)
