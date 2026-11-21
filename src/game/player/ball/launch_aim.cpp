// The aim of a pair launch (ai_pair_launch_general): for the side's controller record it gives the launch heading,
// a turn allowance and a speed. The allowance and speed come from the ball's height (+12) in four bands; the heading
// normally points from the player to the ball, to the midpoint of one of its pair-table rows, or keeps the ball's own
// heading near the goal lines; a mark on another player, a reference heading of the controller's team and a
// fall-back aim at the team's 47.5 line then adjust it. Field meanings beyond the mechanics are not established.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs() -> 0..1
constexpr uint32_t kPairMidpoint = 0x0C07BD98;   // ai_pair_midpoint(player, row, &x, &z) -> 0 when the row is unusable
constexpr uint32_t kAngleLimit = 0x0C102502;     // player_angle_within_limit(team, angle, s8) -> index

// Saved r8..r13, fr14, fr15 and pr, plus 48 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 2 * 4 + 4 + 48;
constexpr uint32_t kMidpointX = 4, kMidpointZ = 8;

// The match context (r14).
constexpr uint32_t kCtxDirection = 0;  // word: the direction routine (dx, dz) -> 16-bit angle
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;       // word: the ball record
constexpr uint32_t kWorldMarked = 14504;     // word: a player index, -2 for none
constexpr int32_t kNoPlayer = -2;

// The ball record.
constexpr uint32_t kBallHeading = 6;         // s16
constexpr uint32_t kBallX = 8, kBallHeight = 12, kBallZ = 16;
constexpr uint32_t kBallTermA = 20, kBallTermB = 24;    // floats: the direction routine of (|B|, A) gives a turn

// The controller record handed in: +0 the player, +4 its AI record.
constexpr uint32_t kControllerPlayer = 0, kControllerAi = 4;
constexpr uint32_t kControllerMode = 18;     // u8: non-zero skips the mark test and applies the team heading pull

constexpr uint32_t kPlayerSlot = 12;         // s8: the player's own index (compared with the marked index)
constexpr uint32_t kPlayerSide = 14;         // s8
constexpr uint32_t kPlayerState = 68;        // u16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr uint32_t kAiPairRecord = 628;      // word: a record whose +84 word is a signed angle
constexpr uint32_t kPairAngle = 84;
constexpr uint32_t kAiHeading = 244;         // s16
constexpr uint32_t kAiRowCode = 960;         // word: picks the pair-table row

constexpr uint32_t kTeamLines = 64;          // floats: z values indexed by player_angle_within_limit, +76 the x sign
constexpr uint32_t kTeamSign = 76;
constexpr uint32_t kTeamLimitCode = 48;      // s8: handed to player_angle_within_limit
constexpr uint32_t kTeamHeading = 88;        // s16

// The four ball-height bands: above 2.3, 1.8, 1.0, and the rest.
constexpr float kHighBall = 0x1.266666p+1f;    // 2.3 (0x40133333)
constexpr float kMidBall = 0x1.ccccccp+0f;     // 1.8 (0x3FE66666)
constexpr float kLowBall = 1.0f;
constexpr int16_t kTurnHigh = 4096, kTurnLow = 2048, kTurnGround = 0;
constexpr float kSpeedHigh = 0x1.6f1c6ep+3f;   // 11.47222 (0x41378E37)
constexpr float kSpeedMid = 0x1.895552p+3f;    // 12.291665 (0x4144AAA9)
constexpr float kSpeedLow = 0x1.a38e34p+3f;    // 13.111109 (0x4151C71A)
constexpr float kSpeedGround = 0x1.bdc718p+3f; // 13.930553 (0x415EE38C)

constexpr float kLineOuter = 52.0f, kLineInner = 46.5f;  // |x| band near the goal line where the ball's heading is kept
constexpr float kKeepChance = 0x1.333332p-1f;  // 0.6 (0x3F199999)
constexpr float kSpeedFactor = 0x1.ccccccp-1f;   // 0.9 (0x3F666666)
constexpr int32_t kTurnCap = 12288;
constexpr float kMarkOffset = 8.5f;
constexpr float kFallbackLine = 47.5f, kFallbackDepth = 33.0f;

constexpr uint32_t kQuarterTurn = 16383;
constexpr uint32_t kMarkWindow = 4096;
constexpr int32_t kPullWindow = 4095;

constexpr uint16_t kStateKeepA = 754, kStateKeepB = 755;           // keep the ball's heading without the roll
constexpr uint16_t kStateMidpointA = 734, kStateMidpointB = 735;   // aim at pair-table row 2
constexpr uint16_t kStateBallA = 751, kStateBallB = 752, kStateBallC = 753;  // aim at the ball

uint32_t ball(ContextPointer context) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
}

// The context's direction routine for (dx, dz), sign-extended from 16 bits as the original keeps it.
int32_t direction(ContextPointer context, float dx, float dz) {
    return static_cast<int16_t>(call_game<uint32_t>(load<uint32_t>(context.address + kCtxDirection), dx, dz));
}

int32_t wrapped(int32_t angle) { return static_cast<int16_t>(angle); }

// |angle| taken to 16 bits.
uint32_t size16(int32_t angle) { return static_cast<uint32_t>(angle < 0 ? -angle : angle) & 0xFFFF; }

// The size of the pair record's angle (the AI record's +628, its +84 word).
uint32_t pair_angle_size(uint32_t ai) {
    return size16(static_cast<int32_t>(load<uint32_t>(load<uint32_t>(ai + kAiPairRecord) + kPairAngle)));
}

// The pair-table row for the AI record's row code: 5/6 -> 3, 7/8 -> 4, 9 and above one less, the rest as is.
int32_t row_for_code(int32_t code) {
    if (code == 5 || code == 6) return 3;
    if (code == 7 || code == 8) return 4;
    if (code >= 9) return code - 1;
    return code;
}

// The heading from the player toward the ball, a pair midpoint, or the midpoint mirrored through the ball.
int32_t base_heading(ContextPointer context, const GuestFrame& frame, uint32_t player, uint32_t ai, uint32_t team,
                     uint16_t state) {
    if (state == kStateMidpointA || state == kStateMidpointB) {
        call_game<int32_t>(kPairMidpoint, player, int32_t{2}, frame[kMidpointX], frame[kMidpointZ]);
        const float dz = load<float>(frame[kMidpointZ]) - load<float>(player + kPlayerZ);
        const float dx = load<float>(frame[kMidpointX]) - load<float>(player + kPlayerX);
        return direction(context, dx, dz);
    }
    const bool towardBall = pair_angle_size(ai) >= kQuarterTurn || state == kStateBallA || state == kStateBallB ||
                            state == kStateBallC;
    if (!towardBall) {
        const int32_t row = row_for_code(static_cast<int32_t>(load<uint32_t>(ai + kAiRowCode)));
        if (call_game<int32_t>(kPairMidpoint, player, row, frame[kMidpointX], frame[kMidpointZ]) != 0) {
            const float mx = load<float>(frame[kMidpointX]), mz = load<float>(frame[kMidpointZ]);
            const float ahead = load<float>(team + kTeamSign) * (mx - load<float>(ball(context) + kBallX));
            const uint32_t from = ball(context);
            // Both cases take dz = ball - midpoint; only dx flips (as the original has it).
            const float dz = load<float>(from + kBallZ) - mz;
            const float dx = ahead > 0.0f ? load<float>(from + kBallX) - mx : mx - load<float>(from + kBallX);
            return direction(context, dx, dz);
        }
    }
    const uint32_t from = ball(context);
    const float dz = load<float>(from + kBallZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(from + kBallX) - load<float>(player + kPlayerX);
    return direction(context, dx, dz);
}

}  // namespace

// ai_pair_launch_aim @0C0A3AC4 (controller, &heading s16, &turn s16, &speed float); called by ai_pair_launch_general.
void pair_launch_aim(uint32_t controller, uint32_t headingOut, uint32_t turnOut, uint32_t speedOut,
                     ContextPointer context) {
    const uint32_t player = load<uint32_t>(controller + kControllerPlayer);
    const uint32_t ai = load<uint32_t>(controller + kControllerAi);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * load<int8_t>(player + kPlayerSide));
    const float distanceFromCentre = std::fabs(load<float>(player + kPlayerX));
    const uint16_t state = load<uint16_t>(player + kPlayerState);
    const GuestFrame frame(kFrameBytes);

    if (load<float>(ball(context) + kBallHeight) > kHighBall) {
        store<int16_t>(turnOut, kTurnHigh);
        store<float>(speedOut, kSpeedHigh);
    } else if (load<float>(ball(context) + kBallHeight) > kMidBall) {
        store<int16_t>(turnOut, kTurnHigh);
        store<float>(speedOut, kSpeedMid);
    } else if (load<float>(ball(context) + kBallHeight) > kLowBall) {
        store<int16_t>(turnOut, kTurnLow);
        store<float>(speedOut, kSpeedLow);
    } else {
        store<int16_t>(turnOut, kTurnGround);
        store<float>(speedOut, kSpeedGround);
    }

    // Near a goal line, with the pair record's angle a quarter turn or more away, the ball's own heading is kept
    // (always in states 754/755, else on a 0.6 roll); the turn allowance and the speed may grow from the ball's.
    if (pair_angle_size(ai) >= kQuarterTurn && kLineOuter > distanceFromCentre && distanceFromCentre > kLineInner &&
        (state == kStateKeepA || state == kStateKeepB || kKeepChance > call_game<float>(kRandomAbs))) {
        uint32_t from = ball(context);
        const int16_t ballHeading = load<int16_t>(from + kBallHeading);
        const int32_t turn =
            direction(context, std::fabs(load<float>(from + kBallTermB)), load<float>(from + kBallTermA));
        if (load<uint16_t>(turnOut) < static_cast<uint16_t>(turn)) {
            store<int16_t>(turnOut, static_cast<int16_t>(turn));
            if (load<uint16_t>(turnOut) > kTurnCap) store<int16_t>(turnOut, kTurnCap);
        }
        const float current = load<float>(speedOut);
        from = ball(context);
        const float speed = load<float>(from + kBallTermA) * kSpeedFactor;
        if (speed > current) store<float>(speedOut, speed);
        store<int16_t>(headingOut, ballHeading);
        return;
    }

    int32_t heading = base_heading(context, frame, player, ai, team, state);

    // Toward a marked other player when it is roughly ahead (within 4096 of the heading, the direction taken with
    // its z for x as well, as the original does) and the AI record's heading agrees: aim 8.5 beside it.
    const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
    const int32_t marked = static_cast<int32_t>(load<uint32_t>(world + kWorldMarked));
    if (load<int8_t>(controller + kControllerMode) == 0 && marked != kNoPlayer &&
        marked != load<int8_t>(player + kPlayerSlot)) {
        const uint32_t other = load<uint32_t>(context.address + kCtxPlayers + 4 * marked);
        const auto skewed_direction = [&] {
            const float oz = load<float>(other + kPlayerZ);
            const float dz = oz - load<float>(player + kPlayerZ);
            return direction(context, oz - load<float>(player + kPlayerX), dz);
        };
        const int32_t first = wrapped(skewed_direction() - heading);
        const int32_t second = wrapped(skewed_direction() - heading);
        // The second call repeats the first; its difference is negated by the first one's sign, not made absolute.
        const uint32_t offMark = static_cast<uint32_t>(first >= 0 ? second : -second) & 0xFFFF;
        if (offMark < kMarkWindow) {
            const uint32_t offAi = size16(wrapped(load<int16_t>(ai + kAiHeading) - heading));
            if (offAi < kMarkWindow) {
                const float side = load<float>(other + kPlayerZ) > load<float>(player + kPlayerZ) ? -kMarkOffset
                                                                                                  : kMarkOffset;
                const float dz = -load<float>(player + kPlayerZ) + side;
                const float dx = load<float>(other + kPlayerX) - load<float>(player + kPlayerX);
                heading = direction(context, dx, dz);
            }
        }
    }

    // With the controller mode byte set, a heading within 4095 of the team's reference is pushed further from it.
    if (load<uint8_t>(controller + kControllerMode) > 0) {
        const int32_t pull = wrapped(heading - load<int16_t>(team + kTeamHeading));
        if ((pull < 0 ? -pull : pull) < kPullWindow) heading += pull;
    }

    // More than a quarter turn from the team's reference heading: aim at the team's 47.5 line instead, at the z the
    // limit routine picks.
    if (size16(wrapped(load<int16_t>(team + kTeamHeading) - heading)) > kQuarterTurn) {
        const float lineX = load<float>(team + kTeamSign) * kFallbackLine;
        const int32_t index =
            call_game<int32_t>(kAngleLimit, team, heading, int32_t{load<int8_t>(team + kTeamLimitCode)});
        const float lineZ = load<float>(team + kTeamLines + 4 * index) * kFallbackDepth;
        const float dz = lineZ - load<float>(player + kPlayerZ);
        const float dx = lineX - load<float>(player + kPlayerX);
        heading = direction(context, dx, dz);
    }
    store<int16_t>(headingOut, static_cast<int16_t>(heading));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3AC4, ai_pair_launch_aim, game::player::pair_launch_aim)
