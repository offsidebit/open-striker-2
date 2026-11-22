// Ball-heading checks of the kick code: whether the ball travels away from the point the player kicks from.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Match context words.
constexpr uint32_t kCtxWorld = 0x04;  // pointer: the world record
constexpr uint32_t kCtxState = 0x08;  // pointer: the match state record
constexpr uint32_t kCtxTouch = 0x14;  // pointer: a record whose word +0xA0 counts frames since the last touch

// Records behind the world: the ball's current sample.
constexpr uint32_t kWorldBallNow = 0x3898;  // pointer to the ball's current sample
constexpr uint32_t kSampleHeading = 6;      // s16: heading of the ball's travel (binary angle)
constexpr uint32_t kSampleX = 8, kSampleZ = 16;

}  // namespace

// 1 when the player's side has the ball (match state word +0xCC equals the player's side byte +0x0C), more than 8
// frames have passed since the last touch (word +0xA0 of the context's +0x14 record), and the heading from the
// player's kicking point to the ball is within a quarter turn of the ball's own travel heading; else 0.
// The kicking point is the player's position, moved half a unit along the facing (+0x2C, plus a half turn) while the
// owner record's action byte +0x2FE is 1 or 26.
// The heading is computed twice, through the angle routine the context's first word points to, as the original does.
// The original keeps the offset as a 3-vector (dx, dz, -1) and only calls the routine when its third component is
// negative - always; the other path would take an uninitialised frame word, mirrored here.
int32_t ball_travel_aligned(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;       // return address and 52 bytes of locals
    constexpr uint32_t kUnsetFrameWord = 40;   // frame word never written by the original
    constexpr uint32_t kStateSide = 0xCC, kTouchFrames = 0xA0;
    constexpr uint32_t kPlayerSide = 0x0C, kPlayerFacing = 0x2C, kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kOwnerAction = 0x2FE;
    constexpr uint32_t kActionStepA = 1, kActionStepB = 26;
    constexpr int32_t kMinTouchFrames = 8;
    constexpr uint32_t kHalfTurn = 0x8000, kAngleMask = 0xFFFF;
    constexpr int32_t kQuarterTurn = 16383;
    const float kFootReach = 0.5f;
    const float kThirdComponent = -1.0f;

    const GuestFrame frame(kFrameBytes);
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide)));
    if (load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateSide) != side) return 0;
    const uint32_t touch = load<uint32_t>(context.address + kCtxTouch);
    if (!(static_cast<int32_t>(load<uint32_t>(touch + kTouchFrames)) > kMinTouchFrames)) return 0;

    const uint32_t action = load<uint8_t>(load<uint32_t>(player + Player::kTeamPointer) + kOwnerAction);
    float x, z;
    if (action == kActionStepA || action == kActionStepB) {
        const uint32_t angle = (load<uint32_t>(player + kPlayerFacing) + kHalfTurn) & kAngleMask;
        const math::SineCosine direction = math::fsca_sin_cos(angle);
        x = load<float>(player + kPlayerX) + direction.sin * kFootReach;
        z = load<float>(player + kPlayerZ) + direction.cos * kFootReach;
    } else {
        x = load<float>(player + kPlayerX);
        z = load<float>(player + kPlayerZ);
    }

    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBallNow);
    const float dz = load<float>(ball + kSampleZ) - z;
    const float dx = load<float>(ball + kSampleX) - x;
    // (The original adds -0.0 to both before the call, which leaves them unchanged.)
    const auto heading_to_ball = [&]() -> uint32_t {
        if (0.0f > kThirdComponent) {
            const uint32_t routine = load<uint32_t>(context.address);
            return static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
        }
        return load<uint32_t>(frame[kUnsetFrameWord]);
    };
    const auto ball_heading = [&]() -> uint32_t {
        const uint32_t now = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBallNow);
        return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(now + kSampleHeading)));
    };

    // Signed 16-bit difference first, then its magnitude from a second, identical evaluation.
    uint32_t heading = heading_to_ball();
    const int16_t first = static_cast<int16_t>(heading - ball_heading());
    int32_t magnitude;
    heading = heading_to_ball();
    const int16_t second = static_cast<int16_t>(heading - ball_heading());
    if (first >= 0) {
        magnitude = second;
    } else {
        magnitude = -static_cast<int32_t>(second);
    }
    return static_cast<int32_t>(static_cast<uint32_t>(magnitude) & kAngleMask) < kQuarterTurn ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BD3B8, player_ball_travel_aligned, game::player::ball_travel_aligned)
