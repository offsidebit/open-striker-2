// Per-frame easing of a player's motion offsets: four floats (+144, +148, +152, +156) are moved towards targets
// that depend on the player's mode byte (+176) and position, each by at most a fixed step per frame
// (math_clamp_offset_float).
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerX = 36;            // float: x position (on the pitch's long axis)
constexpr uint32_t kPlayerZ = 44;            // float: z position
constexpr uint32_t kPlayerSpeed = 124;       // float: scaled into the reach target in mode 2
constexpr uint32_t kOffsetSide = 144;        // float: eased towards the side target
constexpr uint32_t kOffsetLift = 148;        // float: eased towards 0 or 1 (z beyond 29)
constexpr uint32_t kOffsetForward = 152;     // float: eased towards the forward target
constexpr uint32_t kOffsetReach = 156;       // float: eased first; feeds the side/forward targets in mode 2
constexpr uint32_t kPlayerMode = 176;        // byte: 2 and 3 are special

constexpr uint32_t kContextActive = 8;       // word: record whose word at +60 is the active player index
constexpr uint32_t kActiveIndex = 60;
constexpr uint32_t kContextPlayers = 196;    // words: player records
constexpr uint32_t kPlayerTeam = 0xD00;      // word: team record
constexpr uint32_t kTeamHeading = 640;       // word of the team record: binary angle

constexpr uint32_t kClampOffset = 0x0C07A452;  // math_clamp_offset_float(value, target, step) -> float

float ease(float value, float target, float step) {
    return call_game<float>(kClampOffset, value, target, step);
}

}  // namespace

// player_ease_motion_offsets: mode 2 eases the reach offset towards 1 + speed/30 and aims the side and forward offsets along the
// active team's heading at that reach (forward gets 3.5 more); mode 3 uses smaller steps when z is at most -26;
// other modes ease the reach offset back to 0. Near the -z end the forward target is at least 0.8, beyond z 29 the
// lift target is 1, and beyond |x| 47.5 the side target is first pulled towards the inward unit direction.
// Returns the last eased value (lift), which the original leaves in fr0.
float ease_motion_offsets(uint32_t player, ContextPointer context) {
    constexpr int32_t kModeReach = 2, kModeLow = 3;
    constexpr float kReachStep = 0x1.bed61ap-6f;      // game value 0.0272727255 (0x3CDF6B0D)
    constexpr float kOffsetStep = 0x1.bed61ap-5f;     // game value 0.054545451 (0x3D5F6B0D)
    constexpr float kLowReachStep = 0x1.0c1a0ep-7f;   // game value 0.0081818169 (0x3C060D07)
    constexpr float kLowOffsetStep = 0x1.0c1a0ep-6f;  // game value 0.0163636338 (0x3C860D07)
    constexpr float kSpeedDivisor = 30.0f;
    constexpr float kForwardBias = 3.5f;
    constexpr float kLowZLimit = -26.0f;
    constexpr float kNearEndZ = -0x1.b33330p+3f;      // game value -13.5999985 (0xC1599998)
    constexpr float kMinForward = 0x1.999998p-1f;     // game value 0.799999952 (0x3F4CCCCC)
    constexpr float kLiftZ = 29.0f;
    constexpr float kSideLimitX = 47.5f;
    constexpr float kSideStep = 0x1.47ae14p-7f;       // game value 0.00999999978 (0x3C23D70A)
    constexpr float kForwardStepScale = 0.5f;
    constexpr float kLiftStepScale = 0x1.999998p-3f;  // game value 0.199999988 (0x3E4CCCCC)

    GuestFrame frame(40);  // five saved registers (four floats), the return address and four local words
    float reachStep = kReachStep;
    float offsetStep = kOffsetStep;
    float side, forward;
    const uint8_t mode = load<uint8_t>(player + kPlayerMode);
    if (mode == kModeReach) {
        const uint32_t ctx = context.address;
        const uint32_t active = load<uint32_t>(load<uint32_t>(ctx + kContextActive) + kActiveIndex);
        const uint32_t record = load<uint32_t>(ctx + kContextPlayers + 4 * active);
        const uint32_t heading = load<uint32_t>(load<uint32_t>(record + kPlayerTeam) + kTeamHeading);
        const float target = load<float>(player + kPlayerSpeed) * 1.0f / kSpeedDivisor + 1.0f;
        store<float>(player + kOffsetReach, ease(load<float>(player + kOffsetReach), target, reachStep));
        const math::SineCosine direction = math::fsca_sin_cos(heading);
        const float reach = load<float>(player + kOffsetReach);
        side = reach * direction.sin;
        forward = direction.cos * reach + kForwardBias;
    } else {
        side = 0.0f;
        forward = 0.0f;
        if (mode == kModeLow && !(load<float>(player + kPlayerZ) > kLowZLimit)) {
            reachStep = kLowReachStep;
            offsetStep = kLowOffsetStep;
        }
        store<float>(player + kOffsetReach, ease(load<float>(player + kOffsetReach), 0.0f, reachStep));
    }

    if (!(load<float>(player + kPlayerZ) > kNearEndZ) && !(forward > kMinForward)) forward = kMinForward;
    const float lift = load<float>(player + kPlayerZ) > kLiftZ ? 1.0f : 0.0f;
    if (std::fabs(load<float>(player + kPlayerX)) > kSideLimitX) {
        const float inward = load<float>(player + kPlayerX) > 0.0f ? -1.0f : 1.0f;
        side = ease(side, inward, kSideStep);
    }
    store<float>(player + kOffsetSide, ease(load<float>(player + kOffsetSide), side, offsetStep));
    store<float>(player + kOffsetForward,
                 ease(load<float>(player + kOffsetForward), forward, offsetStep * kForwardStepScale));
    const float eased = ease(load<float>(player + kOffsetLift), lift, offsetStep * kLiftStepScale);
    store<float>(player + kOffsetLift, eased);
    return eased;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079CB4, player_ease_motion_offsets, game::player::ease_motion_offsets)
