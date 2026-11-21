// The animation probe: a spare animation record held by the match context (its word +0x128) on which the player code
// replays a player's animation to see where it leads. The probe routine (0C0DA9DC) copies the pose groups selected by
// a mask from the player to the probe, starts the animation there and, when asked to advance, plays it from a start
// frame to an end frame and moves the probe by the root motion between them (scaled per axis and turned by a
// heading); the probe is drawn unless it advanced with an empty mask. These are its four callers' argument sets.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// (source, anim, flags, mask, startFrame, endFrame, x, z, scaleX, scaleZ) with two stack words: the heading, then a
// non-zero "advance" flag.
constexpr uint32_t kProbe = 0x0C0DA9DC;

// Fields of the player's animation record that are handed to the probe.
constexpr uint32_t kAnimFlags = 0x18;     // word
constexpr uint32_t kHeading = 0x2C;       // word: the angle the root motion is turned by
constexpr uint32_t kAnimId = 0x44;        // s16 as the probe reads it
constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;
constexpr uint32_t kScaleX = 0x494, kScaleZ = 0x498;  // root motion scale per axis
constexpr uint32_t kFrame = 0x4A0;        // current frame

constexpr uint32_t kHold = 0, kAdvance = 1;

int32_t anim_id(uint32_t player) { return load<int16_t>(player + kAnimId); }

}  // namespace

// Puts the probe in the player's pose at `frame` of the player's animation (copying the pose groups of `mask`) and
// draws it there.
void player_probe_pose(uint32_t player, uint32_t mask, float frame) {
    constexpr uint32_t kFrameBytes = 16;  // a register, fr15, the return address and the mask
    const GuestFrame guestFrame(kFrameBytes);
    store<uint32_t>(guestFrame[0], mask);
    const PushedWords stackArguments{kHold, load<uint32_t>(player + kHeading)};
    call_game<void>(kProbe, player, anim_id(player), load<uint32_t>(player + kAnimFlags), load<uint32_t>(guestFrame[0]),
                    frame, frame, load<float>(player + kPositionX), load<float>(player + kPositionZ),
                    load<float>(player + kScaleX), load<float>(player + kScaleZ));
}

// Plays the player's animation on the probe from the current frame to `endFrame`, moving it by the root motion; no
// pose groups are copied and the probe is not drawn.
void player_probe_advance(uint32_t player, float endFrame) {
    constexpr uint32_t kFrameBytes = 12;  // a register, the return address and the end frame
    const GuestFrame guestFrame(kFrameBytes);
    store<float>(guestFrame[0], endFrame);
    const PushedWords stackArguments{kAdvance, load<uint32_t>(player + kHeading)};
    call_game<void>(kProbe, player, anim_id(player), load<uint32_t>(player + kAnimFlags), 0u,
                    load<float>(player + kFrame), load<float>(guestFrame[0]), load<float>(player + kPositionX),
                    load<float>(player + kPositionZ), load<float>(player + kScaleX), load<float>(player + kScaleZ));
}

// Advances the probe through an explicit animation: everything but the scales (1, 1) is the caller's, and the
// fourth argument is the heading.
void player_probe_advance_unscaled(uint32_t source, uint32_t anim, uint32_t flags, uint32_t heading, float startFrame,
                                   float endFrame, float x, float z) {
    constexpr uint32_t kFrameBytes = 12;  // fr15, the return address and the heading
    const GuestFrame guestFrame(kFrameBytes);
    store<uint32_t>(guestFrame[0], heading);
    const PushedWords stackArguments{kAdvance, load<uint32_t>(guestFrame[0])};
    call_game<void>(kProbe, source, anim, flags, 0u, startFrame, endFrame, x, z, 1.0f, 1.0f);
}

// As player_probe_advance, copying the pose groups of `mask` first (and drawing the probe unless the mask is empty).
void player_probe_advance_masked(uint32_t player, uint32_t mask, float endFrame) {
    constexpr uint32_t kFrameBytes = 16;  // a register, the return address, the mask and the end frame
    const GuestFrame guestFrame(kFrameBytes);
    store<uint32_t>(guestFrame[0], mask);
    store<float>(guestFrame[4], endFrame);
    const PushedWords stackArguments{kAdvance, load<uint32_t>(player + kHeading)};
    call_game<void>(kProbe, player, anim_id(player), load<uint32_t>(player + kAnimFlags),
                    load<uint32_t>(guestFrame[0]), load<float>(player + kFrame), load<float>(guestFrame[4]),
                    load<float>(player + kPositionX), load<float>(player + kPositionZ), load<float>(player + kScaleX),
                    load<float>(player + kScaleZ));
}

namespace {

constexpr uint32_t kAnimSet = 0x0C0DA4E0;       // player_anim_set(record, anim, flags, frame, rate)
constexpr uint32_t kAnimSetFrame = 0x0C0DA85E;  // player_anim_set_frame(record, frame)
constexpr uint32_t kSnapshotPose = 0x0C0A87B8;  // player_snapshot_pose(record, mode)
constexpr uint32_t kDrawModel = 0x0C0AA052;     // model_draw_parts_by_flags(record)

constexpr uint32_t kCtxProbe = 0x128;           // match context word: the probe record

// Pose groups: a mask bit range and the float fields (offsets in the animation record) it selects. Groups are copied
// in this order; the first four only when a bit of kUpperGroups is set, the last two only for kLowerGroups.
struct PoseGroup {
    uint32_t bits;
    uint32_t count;
    uint32_t fields[12];
};
constexpr uint32_t kUpperGroups = 0xFFFC0000u, kLowerGroups = 0x8003FE00u;
constexpr PoseGroup kUpperPose[] = {
    {0xFFFC0000u, 1, {3756}},
    {0x30000000u, 3, {3504, 3516, 3524}},
    {0x0F800000u, 6, {3528, 3536, 3548, 3552, 3564, 3576}},
    {0x007C0000u, 6, {3588, 3596, 3608, 3612, 3624, 3636}},
};
constexpr PoseGroup kLowerPose[] = {
    {0x0001E000u, 6, {3660, 3668, 3672, 3684, 3700, 3704}},
    {0x00001E00u, 6, {3708, 3716, 3720, 3732, 3748, 3752}},
};

// Fields of the animation record.
constexpr uint32_t kProbeMask = 0x20;           // word: the mask of the last run
constexpr uint32_t kRootX = 0x80, kRootZ = 0x88;  // floats: root position of the current frame
constexpr uint32_t kField1140 = 0x474;          // float copied from the source
constexpr uint32_t kVelocityX = 0x488, kVelocityZ = 0x48C;  // floats, cleared
constexpr uint32_t kLoopRootX = 0x4BC, kLoopRootZ = 0x4C0;  // floats: root motion of one loop of the animation
constexpr uint32_t kPoseField3488 = 0xDA0;      // float copied from the source

constexpr uint32_t kKeptFlags = 0x2;            // the one caller flag the probe keeps
constexpr uint32_t kProbeFlags = 0x4051;
constexpr uint32_t kSnapshotStart = 2, kSnapshotEnd = 1;

void copy_float_field(uint32_t to, uint32_t from, uint32_t offset) {
    store<uint32_t>(to + offset, load<uint32_t>(from + offset));
}

void copy_pose_groups(uint32_t probe, uint32_t source, uint32_t mask, const PoseGroup* groups, size_t count) {
    for (size_t g = 0; g < count; ++g) {
        if ((mask & groups[g].bits) == 0) continue;
        for (uint32_t f = 0; f < groups[g].count; ++f) copy_float_field(probe, source, groups[g].fields[f]);
    }
}

}  // namespace

// player_probe_run(source, anim, flags, mask, startFrame, endFrame, x, z, scaleX, scaleZ; heading, advance): see the
// top of the file. The upper pose groups are looked at only when the mask has a bit of kUpperGroups (the first of
// them is that test itself), the lower ones only for a bit of kLowerGroups.
void player_probe_run(uint32_t source, uint32_t anim, uint32_t flags, uint32_t mask, float startFrame, float endFrame,
                      float x, float z, float scaleX, float scaleZ, ContextPointer context) {
    const uint32_t heading = stack_argument<uint32_t>(0);
    const uint32_t advance = stack_argument<uint32_t>(1);
    // The original saves and reloads its caller's fr12..fr15, but the model drawer it calls uses fr13 as scratch
    // without saving it; this puts the caller's values back on the way out.
    const SavedCalleeSavedFloats savedFloats;
    constexpr uint32_t kFrameBytes = 60;  // four registers, fr12..fr15, pr and six words of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t probe = load<uint32_t>(context.address + kCtxProbe);

    if ((mask & kUpperGroups) != 0) {
        copy_pose_groups(probe, source, mask, kUpperPose, sizeof kUpperPose / sizeof kUpperPose[0]);
    }
    if ((mask & kLowerGroups) != 0) {
        copy_pose_groups(probe, source, mask, kLowerPose, sizeof kLowerPose / sizeof kLowerPose[0]);
    }

    const uint32_t probeFlags = (flags & kKeptFlags) | kProbeFlags;
    store<uint32_t>(probe + kProbeMask, mask);
    store<uint32_t>(probe + kHeading, heading);
    copy_float_field(probe, source, kPoseField3488);
    copy_float_field(probe, source, kField1140);

    constexpr float kRate = 1.0f;
    if (advance == 0) {
        // Hold: the probe stands at (x, z) in the pose of `startFrame` and is drawn.
        store<float>(probe + kVelocityZ, 0.0f);
        store<float>(probe + kVelocityX, 0.0f);
        store<float>(probe + kPositionX, x);
        store<float>(probe + kPositionZ, z);
        call_game<void>(kAnimSet, probe, anim, probeFlags, startFrame, kRate);
        call_game<void>(kSnapshotPose, probe, kSnapshotEnd);
        call_game<void>(kDrawModel, probe);
        return;
    }

    // Advance: play from `startFrame` to `endFrame` and move by the root motion between them, scaled per axis and
    // turned by the heading; a backwards run (start after end) crosses the loop point.
    store<float>(probe + kPositionZ, 0.0f);
    store<float>(probe + kPositionX, 0.0f);
    store<float>(probe + kVelocityZ, 0.0f);
    store<float>(probe + kVelocityX, 0.0f);
    call_game<void>(kAnimSet, probe, anim, probeFlags, startFrame, kRate);
    call_game<void>(kSnapshotPose, probe, kSnapshotStart);
    const float startX = load<float>(probe + kRootX);
    const float startZ = load<float>(probe + kRootZ);
    call_game<void>(kAnimSetFrame, probe, endFrame);
    call_game<void>(kSnapshotPose, probe, kSnapshotEnd);

    float dx = 0.0f, dz = 0.0f;
    if (startFrame > endFrame) {
        dx = (load<float>(probe + kLoopRootX) + load<float>(probe + kRootX) - startX) * scaleX;
        dz = load<float>(probe + kLoopRootZ) + load<float>(probe + kRootZ) - startZ;
    } else {
        dx = (load<float>(probe + kRootX) - startX) * scaleX;
        dz = load<float>(probe + kRootZ) - startZ;
    }
    dz = dz * scaleZ;
    const math::SineCosine turn = math::fsca_sin_cos(load<uint32_t>(probe + kHeading));
    const float dzSin = dz * turn.sin;
    const float turnedX = turn.cos * dx + dzSin;
    const float dzCos = dz * turn.cos;
    const float turnedZ = dzCos - dx * turn.sin;
    store<float>(probe + kPositionX, x + turnedX);
    store<float>(probe + kPositionZ, z + turnedZ);
    if (mask != 0) call_game<void>(kDrawModel, probe);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DA884, player_probe_pose, game::player::player_probe_pose)
VS2_GAME_FUNCTION(0x0C0DA91A, player_probe_advance, game::player::player_probe_advance)
VS2_GAME_FUNCTION(0x0C0DA958, player_probe_advance_unscaled, game::player::player_probe_advance_unscaled)
VS2_GAME_FUNCTION(0x0C0DA97A, player_probe_advance_masked, game::player::player_probe_advance_masked)
VS2_GAME_FUNCTION(0x0C0DA9DC, player_probe_run, game::player::player_probe_run)
