// Approach choice towards the ball: when the direction from the player to the ball differs from the ball's own
// heading by more than a quarter turn, one of three point tables is chosen by how much farther the player is (AI float
// +0x9C) than the team's active player, and the prediction helper (0C0E2330) works with it. Otherwise the result is 9.
// What the tables hold and what the result codes mean is not established.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// (player, table, angle, value, x, z) with two stack words; returns a code.
constexpr uint32_t kPredict = 0x0C0E2330;
constexpr uint32_t kTableFar = 0x0C1637D8, kTableMiddle = 0x0C1637C4, kTableNear = 0x0C1637B0;
constexpr int32_t kNoChoice = 9;

// World record words: the ball's current and previous samples, and a word that forces the middle table.
constexpr uint32_t kWorldBallNow = 0x3898, kWorldBallBefore = 0x389C;
constexpr uint32_t kWorldForceMiddle = 14636;
constexpr uint32_t kSampleHeading = 6;             // s16 in the current sample
constexpr uint32_t kSampleX = 8, kSampleZ = 16;    // floats in the previous sample

// Player record.
constexpr uint32_t kTurnA = 44, kTurnB = 48;       // words; equal = keep the AI's own heading
constexpr uint32_t kTeamIndex = 15;                // s8: index into MatchContext::team for this check
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;

// AI record.
constexpr uint32_t kAiHeading = 136;               // word
constexpr uint32_t kAiDistance = 156;              // float
constexpr uint32_t kAiAlert = 17;                  // s8
constexpr uint32_t kAiFlags = 180;                 // word; bits 0x60 tested
constexpr uint32_t kAlertFlags = 0x60;

// Team record word: the index of the team's active player.
constexpr uint32_t kTeamActive = 776;

constexpr int32_t kQuarterTurn = 16383;

}  // namespace

// The fifth argument (a stack word) and the fourth (`passed`) go to the prediction helper as its two stack
// arguments; `angle` (as a 16-bit value) and `value` become its third and fourth register arguments, (x, z) its
// floats.
int32_t ball_approach_choice(uint32_t player, uint32_t angle, uint32_t value, uint32_t passed, float x, float z,
                             ContextPointer context) {
    const uint32_t fifth = stack_argument<uint32_t>(0);
    constexpr uint32_t kFrameBytes = 44;  // three registers, fr14, fr15, the return address and five local words
    constexpr uint32_t kLocalPassed = 0, kLocalAngle = 4, kLocalValue = 8, kLocalWorld = 12, kLocalBall = 16;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    store<uint16_t>(frame[kLocalAngle], static_cast<uint16_t>(angle));
    store<uint32_t>(frame[kLocalValue], value);
    store<uint32_t>(frame[kLocalPassed], passed);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);

    uint32_t heading;
    if (load<uint32_t>(player + kTurnA) == load<uint32_t>(player + kTurnB)) {
        heading = load<uint32_t>(ai + kAiHeading);
    } else {
        const uint32_t world = ctx.world();
        const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
        store<uint32_t>(frame[kLocalWorld], world);
        const uint32_t ball = load<uint32_t>(world + kWorldBallBefore);
        store<uint32_t>(frame[kLocalBall], ball);
        const float dz = load<float>(ball + kSampleZ) - load<float>(player + kPositionZ);
        const float dx = load<float>(ball + kSampleX) - load<float>(player + kPositionX);
        heading = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
    }

    const uint32_t ballNow = load<uint32_t>(ctx.world() + kWorldBallNow);
    const int32_t ballHeading = load<int16_t>(ballNow + kSampleHeading);
    const int32_t difference = static_cast<int16_t>(heading - static_cast<uint32_t>(ballHeading));
    const uint32_t magnitude = static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
    if (static_cast<int32_t>(magnitude) <= kQuarterTurn) return kNoChoice;

    uint32_t table = kTableMiddle;
    if (load<uint32_t>(ctx.world() + kWorldForceMiddle) == 0) {
        const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));
        const uint32_t active = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamActive)));
        const uint32_t activeAi = load<uint32_t>(active + kAiRecord);
        const float behind = load<float>(activeAi + kAiDistance) - load<float>(ai + kAiDistance);
        constexpr float kFar = 6.0f, kAlertNear = 8.0f, kNear = 1.5f;
        const bool alert = load<int8_t>(ai + kAiAlert) != 0 && (load<uint32_t>(ai + kAiFlags) & kAlertFlags) != 0;
        if (alert) {
            // An alerted player close behind makes no choice at all.
            if (kFar > behind) return kNoChoice;
            table = kAlertNear > behind ? kTableMiddle : kTableFar;
        } else if (behind > kFar) {
            table = kTableFar;
        } else {
            table = behind > kNear ? kTableMiddle : kTableNear;
        }
    }

    const PushedWords stackArguments{fifth, load<uint32_t>(frame[kLocalPassed])};
    return call_game<int32_t>(kPredict, player, table, static_cast<int32_t>(load<int16_t>(frame[kLocalAngle])),
                              load<uint32_t>(frame[kLocalValue]), x, z);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E21C0, ball_approach_choice, game::player::ball_approach_choice)
