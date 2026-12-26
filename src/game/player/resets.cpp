// Resets of player sub-states (pass target, timers, flag blocks) and a few tests on the player's state byte and flags.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = 0xD00;  // pointer to the team record in the player/match record
constexpr uint32_t kStateByte = 0x2FE;    // byte in the team record
constexpr uint8_t kStateKinds[] = {1, 24, 26};
constexpr uint32_t kFlagsWord = 0x18;     // word whose bits 10 and 11 are tested

}  // namespace

// True when the state byte of the team record (+0xD00 -> +0x2FE) is 1, 0x18 or 0x1A. The meaning of those states is
// not known.
bool state_is_special(uint32_t record) {
    const uint32_t team = load<uint32_t>(record + kTeamPointer);
    const uint8_t state = load<uint8_t>(team + kStateByte);
    for (const uint8_t kind : kStateKinds) {
        if (state == kind) return true;
    }
    return false;
}

// True when bit 10 of the flags word at +0x18 is set and bit 11 is clear.
bool flags_bit10_without_bit11(uint32_t record) {
    const uint32_t flags = load<uint32_t>(record + kFlagsWord);
    if (((flags >> 10) & 1) == 0) return false;
    return ((flags >> 11) & 1) == 0;
}

// Clears the byte at +0xF; when the byte at +0xE is at least 2 it is lowered by 2.
void clear_pending_role(uint32_t record) {
    store<uint8_t>(record + 0xF, 0);
    const int8_t level = load<int8_t>(record + 0xE);
    if (level != 0 && level >= 2) store<uint8_t>(record + 0xE, static_cast<uint8_t>(level - 2));
}

// Forgets the pass target: indices at +0x1C and +0x20 become -1, the words +0x24..+0x30 and the bytes +0x18, +0x68 and
// +0x339 become 0.
void clear_pass_state(uint32_t player) {
    constexpr uint32_t kTrailingByte = 0x339;
    store<uint32_t>(player + 0x24, 0);
    store<uint32_t>(player + 0x1C, 0xFFFFFFFF);
    store<uint32_t>(player + 0x20, 0xFFFFFFFF);
    store<uint32_t>(player + 0x28, 0);
    store<uint32_t>(player + 0x2C, 0);
    store<uint32_t>(player + 0x30, 0);
    store<uint8_t>(player + 0x18, 0);
    store<uint8_t>(player + 0x68, 0);
    store<uint8_t>(player + kTrailingByte, 0);
}

// Zeroes the eight bytes at +0x2D0..+0x2D7.
void clear_flags_0x2d0(uint32_t player) {
    constexpr uint32_t kFlagBlock = 0x2D0;
    constexpr uint32_t kFlagBlockSize = 8;
    for (uint32_t i = 0; i < kFlagBlockSize; ++i) store<uint8_t>(player + kFlagBlock + i, 0);
}

// Resets the counters at +0xA4, +0xA8, +0xAC, +0xB0 and +0xBC, sets the flag bytes +0xB4..+0xB6 and starts the timer
// at +0xB8 with 600.
void reset_state_600(uint32_t player) {
    constexpr uint32_t kTimerStart = 600;
    store<uint32_t>(player + 0xA4, 0);
    store<uint8_t>(player + 0xB6, 1);
    store<uint8_t>(player + 0xB5, 1);
    store<uint8_t>(player + 0xB4, 1);
    store<uint32_t>(player + 0xB8, kTimerStart);
    store<uint32_t>(player + 0xBC, 0);
    store<uint32_t>(player + 0xAC, 0);
    store<uint32_t>(player + 0xA8, 0);
    store<uint32_t>(player + 0xB0, 0);
}

// Puts the player's motion fields back to rest: floats +0x04..+0x58 and others to 0.0, the pair at +0x78/+0x7C to
// 11.3, the slot byte at +0xCF to 0xFF (no slot), the bytes at +0xA4/+0xA5 to 14. The stores appear in the order of the
// original, which is not address order.
void reset_motion(uint32_t player) {
    camera::CameraRecord& cam = camera::camera_record(player);
    constexpr float kRestScale = 11.299999237060547f;
    constexpr uint8_t kNoSlot = 0xFF;
    cam.pitch = 0.0f;
    cam.pitchGoal = 0.0f;
    cam.eyeStep.z = 0.0f;
    cam.eyeStep.y = 0.0f;
    cam.eyeStep.x = 0.0f;
    cam.eyeTarget.z = 0.0f;
    cam.eyeTarget.y = 0.0f;
    cam.eyeTarget.x = 0.0f;
    cam.lookAtStep.z = 0.0f;
    cam.lookAtStep.y = 0.0f;
    cam.lookAtStep.x = 0.0f;
    cam.lookAtTarget.z = 0.0f;
    cam.lookAtTarget.y = 0.0f;
    cam.lookAtTarget.x = 0.0f;
    cam.lookAt.z = 0.0f;
    cam.lookAt.y = 0.0f;
    cam.lookAt.x = 0.0f;
    cam.previousEye.z = 0.0f;
    cam.previousEye.y = 0.0f;
    cam.previousEye.x = 0.0f;
    cam.eye.z = 0.0f;
    cam.eye.y = 0.0f;
    cam.eye.x = 0.0f;
    cam.targetHeld = 0;
    cam.limitsEasing = 0;
    cam.holding = 0;
    cam.holdTime = 0;
    cam.targetKnownFrames = 0;
    cam.aimHeading = 0;
    cam.blendStep = 0.0f;
    cam.blendStart.z = 0.0f;
    cam.blendStart.y = 0.0f;
    cam.blendStart.x = 0.0f;
    cam.blendMode = 0;
    cam.motionDirty = 0;
    cam.state = 0;
    cam.distanceGoal = kRestScale;
    cam.distance = kRestScale;
    cam.distanceStep = 0.0f;
    cam.shot = 0;
    cam.tracking = 0;
    cam.subjectClass = 0;
    cam.stateFrames = 0;
    cam.previousShot = kNoSlot;
    cam.offsetReach = 0.0f;
    cam.offset.z = 0.0f;
    cam.offset.y = 0.0f;
    cam.offset.x = 0.0f;
    cam.appliedTurnMode = 14;
    cam.turnMode = 14;
    cam.turnTick = 0;
    cam.lastTurnTick = 0;
    cam.turnTimer = 0;
    cam.lookAtZMax = 0.0f;
    cam.lookAtZMin = 0.0f;
    cam.eyeZMax = 0.0f;
    cam.eyeZMin = 0.0f;
    cam.heading = 0;
    cam.headingCopy = 0;
    cam.action = 0;
    cam.hold = 0;
    cam.swingTimer = 0.0f;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C076EDC, player_reset_motion, game::player::reset_motion)
VS2_GAME_FUNCTION(0x0C0E4C42, player_owner_action_is_special, game::player::state_is_special)
VS2_GAME_FUNCTION(0x0C0E4C66, player_test_flags_0x18, game::player::flags_bit10_without_bit11)
VS2_GAME_FUNCTION(0x0C0E5358, player_clear_pending_role, game::player::clear_pending_role)
VS2_GAME_FUNCTION(0x0C0E75AC, player_clear_pass_state, game::player::clear_pass_state)
VS2_GAME_FUNCTION(0x0C0FFB1E, player_clear_flags_0x2d0, game::player::clear_flags_0x2d0)
VS2_GAME_FUNCTION(0x0C0FFF7C, player_reset_state_600, game::player::reset_state_600)
