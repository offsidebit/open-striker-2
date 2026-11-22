// The target searches of the kind-4 action decider (ai_try_kind4_action): pass 1, 2 or 3 of a search for a point
// the player can reach. Each pass has a 20-byte entry in the table at 0C12BDA4: a mode byte (0: a distance check
// only, 1: a check through the tactical update 0C0E2988) and four floats - the reach limits for a target closer /
// farther than the profile's reach (+4 / +8), and two radii of the tactical check (+12 / +16).
//
// The aim point is where the ball will be when the player arrives (a track point), or the ball itself when there is
// none; its direction from the player is stored as the turn relative to the record's heading. The structure follows
// ai_candidate_rating (candidate_rating.cpp), the neighbouring routine of the same source.
#include <cmath>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;         // word: the world record (its own track, the ball at +14488)
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextClock = 52;        // word: clock record, s16 +16 is the play state
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kWorldBall = 14488;        // word: the ball (x +8, z +16, s16 heading +6)
constexpr uint32_t kBallX = 8, kBallZ = 16, kBallHeading = 6;
constexpr uint32_t kMatchBusy = 0;            // word
constexpr uint32_t kMatchSideA = 60;          // word; -2 means none
constexpr uint32_t kMatchActive = 80;         // word: player index, -2 means none
constexpr int32_t kNone = -2;
constexpr uint32_t kClockState = 16;          // s16
constexpr int16_t kClockInPlay = 2;
constexpr uint32_t kTeamCount = 784;          // word

constexpr uint32_t kRecordHeading = 52;       // word
constexpr uint32_t kRecordAction = 137;       // byte
constexpr uint32_t kPlayerTeam = 14;          // s8
constexpr uint32_t kPlayerFacing = 44;        // word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerProfile = 3328;     // word
constexpr uint32_t kProfileReach = 148;       // float
constexpr uint32_t kProfileKey = 628;         // the profile's lookup key for its context point

constexpr uint32_t kPassTable = 0x0C12BDA4;   // 20-byte entries, see above
constexpr uint32_t kPassEntrySize = 20;
constexpr uint32_t kPassMode = 0;             // byte
constexpr uint32_t kPassReachNear = 4, kPassReachFar = 8;
constexpr uint32_t kPassRadiusA = 12, kPassRadiusB = 16;

constexpr uint32_t kCopyContextPoint = 0x0C068958;  // ai_copy_context_point(out, key, player)
constexpr uint32_t kStepsUntilEntry = 0x0C0686AE;   // ai_steps_until_entry(record, player) -> steps
constexpr uint32_t kTrackPoint = 0x0C071E08;        // match_track_point(world, index, out) -> 0 when none
constexpr uint32_t kTactics = 0x0C0E2988;           // ai_project_action_points(profile, target, 1, out, pushed point)

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)
constexpr float kNegativeZero = -0.0f;          // (0x80000000) added to both deltas, as the original does
constexpr float kFarProfileReach = 2.0f;
constexpr uint32_t kHalfTurn = 32768;
constexpr int32_t kTurnBudget = 36863;          // limit of the summed aim and ball turns
constexpr int32_t kQuarterTurn = 16383;

// |value| cut to 16 bits, as the original's cmp/pz, neg, extu.w.
int32_t magnitude16(int32_t value) {
    return static_cast<int32_t>((value >= 0 ? static_cast<uint32_t>(value) : 0u - static_cast<uint32_t>(value)) &
                                0xFFFF);
}

// The direction routine's result sign-extended, then cut to 16 bits, minus `reference`, sign-extended again.
int32_t turn_from(int32_t angle, uint32_t reference) {
    return static_cast<int16_t>(static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(angle))) - reference);
}

}  // namespace

// ai_kind4_target_search(record, player, pass, out turn): 1 when the pass finds the aim point reachable. The turn
// toward the aim point (relative to the record's heading) is stored first, whatever the outcome of the later checks.
int32_t kind4_target_search(uint32_t record, uint32_t player, uint32_t pass, uint32_t outTurn,
                            ContextPointer context) {
    const uint32_t ctx = context.address;
    const uint32_t passIndex = pass & 0xFF;
    const uint32_t passEntry = kPassTable + kPassEntrySize * passIndex;
    // Six saved registers, fr15, the return address and 36 bytes of locals:
    //   +0 the out pointer, later the reach side (1 within the profile's reach, else -1);
    //   +4 the player's context point (x, z), +12 the aim point (x, z), +20 their difference (x, z, then -1.0).
    GuestFrame frame(68);
    constexpr uint32_t kSlot = 0, kOwn = 4, kAim = 12, kDelta = 20;
    store<uint32_t>(frame[kSlot], outTurn);
    const uint32_t profile = load<uint32_t>(player + kPlayerProfile);

    if (load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchBusy) != 0) return 0;
    if (load<int16_t>(load<uint32_t>(ctx + kContextClock) + kClockState) != kClockInPlay) return 0;
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * signed_index(load<int8_t>(player + kPlayerTeam)));
    const uint32_t minCount = load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideA) == kNone ? 8 : 4;
    if (!(load<uint32_t>(team + kTeamCount) >= minCount)) return 0;

    uint32_t trackOffset;   // track entries past the arrival step
    if (load<int8_t>(passEntry + kPassMode) == 0) {
        if (load<uint8_t>(record + kRecordAction) != 1) return 0;
        if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchActive) == kNone) return 0;
        trackOffset = 10;
    } else {
        if (load<uint8_t>(record + kRecordAction) != 2) return 0;
        trackOffset = passIndex == 2 ? 10 : 15;
    }

    call_game(kCopyContextPoint, frame[kOwn], profile + kProfileKey, player);
    int32_t steps;
    {
        PushedWords saved{frame[kAim]};   // the original keeps the out pointer on the stack across this call
        steps = call_game<int32_t>(kStepsUntilEntry, record, player);
    }
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    if (call_game<int32_t>(kTrackPoint, world, static_cast<uint32_t>(steps) + trackOffset, frame[kAim]) == 0) {
        store<float>(frame[kAim],
                     load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallX));
        store<float>(frame[kAim + 4],
                     load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallZ));
    }
    store<float>(frame[kDelta], load<float>(frame[kAim]) - load<float>(frame[kOwn]));
    store<float>(frame[kDelta + 4], load<float>(frame[kAim + 4]) - load<float>(frame[kOwn + 4]));
    store<float>(frame[kDelta + 8], -1.0f);

    // The original tests the -1.0 it just stored before each use of the difference; the other branches read the
    // word after the locals (never written here: whatever the stack held) and the -1.0 itself.
    uint32_t heading;
    if (0.0f > load<float>(frame[kDelta + 8])) {
        const float dz = load<float>(frame[kDelta + 4]) + kNegativeZero;
        const float dx = load<float>(frame[kDelta]) + kNegativeZero;
        heading = static_cast<uint16_t>(static_cast<int16_t>(context_angle(ctx, dx, dz)));
    } else {
        heading = load<uint32_t>(frame[32]);
    }
    const uint32_t reversed = (heading + kHalfTurn) & 0xFFFF;
    store<int32_t>(load<uint32_t>(frame[kSlot]),
                   static_cast<int16_t>(heading - load<uint32_t>(record + kRecordHeading)));
    const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
    const int32_t ballTurn = static_cast<int16_t>(reversed - static_cast<uint32_t>(load<int16_t>(ball + kBallHeading)));
    const int32_t aimTurn = load<int32_t>(load<uint32_t>(frame[kSlot]));
    if (magnitude16(ballTurn) + magnitude16(aimTurn) >= kTurnBudget) return 0;

    const uint32_t activeIndex = load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchActive);
    const uint32_t target = load<uint32_t>(ctx + kContextPlayers + 4 * activeIndex);
    const uint32_t targetProfile = load<uint32_t>(target + kPlayerProfile);

    float distance;
    if (0.0f > load<float>(frame[kDelta + 8])) {
        const float dz = load<float>(frame[kDelta + 4]);
        const float dzSquare = dz * dz;
        const float dx = load<float>(frame[kDelta]);
        if (kTinySquare > dx * dx + dzSquare) {
            distance = 0.0f;
        } else {
            const float dz2 = load<float>(frame[kDelta + 4]);
            const float dzSquare2 = dz2 * dz2;
            const float dx2 = load<float>(frame[kDelta]);
            distance = std::sqrt(dx2 * dx2 + dzSquare2);
        }
    } else {
        distance = load<float>(frame[kDelta + 8]);
    }
    store<int32_t>(frame[kSlot], 0.0f > distance - load<float>(profile + kProfileReach) ? 1 : -1);

    // The reach limit of the side the distance falls on.
    const auto within_reach_limit = [&] {
        const uint32_t limit = load<int32_t>(frame[kSlot]) > 0 ? kPassReachFar : kPassReachNear;
        return load<float>(passEntry + limit) > distance ? 1 : 0;
    };
    if (load<int8_t>(passEntry + kPassMode) == 0) return within_reach_limit();
    if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideA) == kNone &&
        load<float>(targetProfile + kProfileReach) > kFarProfileReach) {
        return within_reach_limit();
    }
    if (load<uint8_t>(passEntry + kPassMode) != 1) return 0;

    int32_t tactic;
    {
        PushedWords pushed{frame[kOwn]};   // fifth argument: the player's context point
        tactic = call_game<int32_t>(kTactics, profile, target, 1u, frame[kAim]);
    }
    if (tactic == 1) {
        // The tactical update rewrote both points. Their squared distance is compared with the pass's two radii;
        // the facing gap of the two players decides which comparison counts when the first does not settle it.
        const float distanceSquare =
            gfx::vector_unit::planar_length_squared(load<float>(frame[kAim]) - load<float>(frame[kOwn]),
                                                    load<float>(frame[kAim + 4]) - load<float>(frame[kOwn + 4]));
        const int32_t facingGap = static_cast<int16_t>(load<uint32_t>(target + kPlayerFacing) -
                                                       load<uint32_t>(player + kPlayerFacing));
        const float dz = load<float>(frame[kOwn + 4]) - load<float>(frame[kAim + 4]);
        const float dx = load<float>(frame[kOwn]) - load<float>(frame[kAim]);
        const int32_t turn = turn_from(context_angle(ctx, dx, dz), load<uint32_t>(player + kPlayerFacing));
        if (magnitude16(turn) > kQuarterTurn) return 0;
        const auto square_b = [&] {
            const float radius = load<float>(passEntry + kPassRadiusB);
            return radius * radius;
        };
        const auto square_a = [&] {
            const float radius = load<float>(passEntry + kPassRadiusA);
            return radius * radius;
        };
        if (distanceSquare > square_b() && square_a() > distanceSquare) return 1;
        if (magnitude16(facingGap) > kQuarterTurn) return distanceSquare > square_b() ? 1 : 0;
        return square_a() > distanceSquare ? 1 : 0;
    }

    // Otherwise the target player's direction from the player decides: within a quarter turn of the record's
    // heading. The original calls the direction routine once for the sign and again for the magnitude.
    const auto target_turn = [&] {
        const float dz = load<float>(target + kPlayerZ) - load<float>(player + kPlayerZ);
        const float dx = load<float>(target + kPlayerX) - load<float>(player + kPlayerX);
        return turn_from(context_angle(ctx, dx, dz), load<uint32_t>(record + kRecordHeading));
    };
    const int32_t sign = target_turn();
    const int32_t gap = sign >= 0 ? target_turn() : -target_turn();
    if (static_cast<int32_t>(static_cast<uint32_t>(gap) & 0xFFFF) > kQuarterTurn) return 0;
    return within_reach_limit();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0641AE, ai_kind4_target_search, game::player::kind4_target_search)
