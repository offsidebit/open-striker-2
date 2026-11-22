// AI aim heading update (the original's tentative name ai_action_code_for_id does not match what the code does).
// The aim record is the context object's (r14) word +24: u16 +60 is the current aim heading, u16 +62 its centre,
// byte +10 a mode (4 halves the swing around the centre), floats +28/+32 a base point and +92 a radius. The aim
// moves toward the target's profile heading by at most a step (36 for some ids, else 54), is clamped, becomes the
// target's heading (+44), and the target is moved to the point at that heading.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextAim = 24;
constexpr uint32_t kAimMode = 10;             // byte
constexpr uint32_t kAimBaseX = 28, kAimBaseZ = 32, kAimRadius = 92;  // floats
constexpr uint32_t kAimHeading = 60;          // u16
constexpr uint32_t kAimCentre = 62;           // u16
constexpr uint8_t kModeHalved = 4;

constexpr uint32_t kTargetHeading = 44;       // word
constexpr uint32_t kTargetId = 68;            // s16
constexpr uint32_t kTargetX = 1136, kTargetZ = 1144;
constexpr uint32_t kTargetProfile = 3328;
constexpr uint32_t kProfileSide = 64;         // s8: 6..8 turn one way, 2..4 the other
constexpr uint32_t kProfileHeading = 132;     // s16

constexpr uint32_t kClampAimOffset = 0x0C0674FC;   // ai_clamp_aim_offset(player)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, out x, out z, x, z, radius)
constexpr uint32_t kShiftPosition = 0x0C0DADE4;    // player_shift_position(player, dx, dz)

bool is_fixed_id(int32_t id) {
    return id == 420 || id == 421 || id == 444 || id == 445 || id == 433 || id == 434;
}

bool is_short_step_id(int32_t id) {
    return id == 423 || id == 425 || id == 437 || id == 439 || id == 447 || id == 449 || id == 462 || id == 464;
}

// Signed 16-bit difference halved toward zero (the original's cmp/gt + addc + shar).
int32_t half_toward_zero(int32_t value) { return (value + (value < 0 ? 1 : 0)) >> 1; }

}  // namespace

// ai_update_aim_heading @0C0678B4: updates the aim for `target`; `player` is handed to the clamp.
void update_aim_heading(uint32_t player, uint32_t target, ContextPointer context) {
    constexpr uint32_t kShortStep = 36, kLongStep = 54;
    const uint32_t ctx = context.address;
    GuestFrame frame(20);  // two saved registers, the return address and two local words
    const uint32_t profile = load<uint32_t>(target + kTargetProfile);
    const uint32_t aim = load<uint32_t>(ctx + kContextAim);
    uint32_t heading = load<uint16_t>(aim + kAimHeading);
    const uint32_t centre = load<uint16_t>(aim + kAimCentre);
    const int32_t id = load<int16_t>(target + kTargetId);
    if (is_fixed_id(id)) return;
    const uint32_t step = is_short_step_id(id) ? kShortStep : kLongStep;

    uint32_t wanted;
    if (load<uint8_t>(load<uint32_t>(ctx + kContextAim) + kAimMode) == kModeHalved) {
        const int32_t swing = static_cast<int16_t>(load<int16_t>(profile + kProfileHeading) - centre);
        wanted = static_cast<uint32_t>(half_toward_zero(swing)) + centre;
    } else {
        wanted = static_cast<uint32_t>(load<int16_t>(profile + kProfileHeading));
    }
    wanted &= 0xFFFF;

    const int32_t difference = static_cast<int16_t>(wanted - heading);
    const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    if (magnitude >= static_cast<int32_t>(step)) {
        const int8_t side = load<int8_t>(profile + kProfileSide);
        if (side == 6 || side == 7 || side == 8) {
            heading = (heading - step) & 0xFFFF;
        } else if (side == 4 || side == 3 || side == 2) {
            heading = (step + heading) & 0xFFFF;
        }
    } else {
        heading = wanted;
    }
    store<uint16_t>(load<uint32_t>(ctx + kContextAim) + kAimHeading, static_cast<uint16_t>(heading));
    call_game<void>(kClampAimOffset, player);

    const uint32_t clampedAim = load<uint32_t>(ctx + kContextAim);
    const uint32_t clamped = load<uint16_t>(clampedAim + kAimHeading);
    if (load<uint8_t>(clampedAim + kAimMode) == kModeHalved) {
        const int32_t swing = static_cast<int16_t>(clamped - centre);
        store<uint32_t>(target + kTargetHeading, (centre + swing + swing) & 0xFFFF);
    } else {
        store<uint32_t>(target + kTargetHeading, clamped);
    }

    const uint32_t base = load<uint32_t>(ctx + kContextAim);
    call_game<void>(kPolarOffset, load<uint32_t>(target + kTargetHeading), frame[0], frame[4],
                    load<float>(base + kAimBaseX), load<float>(base + kAimBaseZ), load<float>(base + kAimRadius));
    const float dz = load<float>(frame[4]) - load<float>(target + kTargetZ);
    const float dx = load<float>(frame[0]) - load<float>(target + kTargetX);
    call_game<void>(kShiftPosition, target, dx, dz);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0678B4, ai_update_aim_heading, game::player::update_aim_heading)
