// Resets the event ring to the point a player's pose gives: when the player's flag word (+28) has 0x2000 set, the
// pose matrix (the probe's, evaluated first unless the word at +32 overlaps the mask at 0x0C193A40, or the player's
// own) transforms the offset (0, 0, -0.134) and the result is the point; otherwise the point is the player's own
// position with y = 1. The ring is then reset to that point and cleared for the player's slot. The context (r14) is
// the match context: +4 the event ring, +296 the probe record (64-byte slots from +1920). The pose matrix stays loaded
// in XMTRX, with the transformed point as its fourth column, as the original leaves it.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kProbePose = 0x0C0DA884;       // player_probe_pose(player, pose mask, time)
constexpr uint32_t kRingReset = 0x0C070ED6;       // match_ring_reset_keep_event_words(ring, x, y, z)
constexpr uint32_t kEventClear = 0x0C0711A0;      // match_event_clear(ring, owner)

constexpr uint32_t kContextRing = 4;
constexpr uint32_t kContextProbe = 296;           // word: the probe record
constexpr uint32_t kSlotMatrices = 1920;          // the probe's and the player's own pose matrices (64 bytes each)
constexpr uint32_t kPoseMatrix = 1152;            // offset of the one used from kSlotMatrices
constexpr uint32_t kPlayerFlags = 28;             // word: 0x2000 = the pose gives the point
constexpr uint32_t kPlayerPoseFlags = 32;         // word: tested against the mask below
constexpr uint32_t kPlayerOwner = 12;             // s8: the player's slot, owner of the ring
constexpr uint32_t kPlayerAnimTime = 1184;        // float
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kPoseFlagMask = 0x0C193A40;    // word: pose flags that make the player use its own matrix
constexpr uint32_t kPlayerUsesPose = 0x2000;
constexpr uint32_t kPoseMask = 0x00800000;
constexpr float kPointDepth = -0x1.129888p-3f;    // -0.13408

constexpr uint32_t kFrameBytes = 12 + 28;         // saved registers and the point
}  // namespace

void player_apply_pose_xform(uint32_t player, ContextPointer context) {
    vu::require_single_moves("player_apply_pose_xform");
    GuestFrame frame(kFrameBytes);
    float x;
    float y;
    float z;
    if ((load<uint32_t>(player + kPlayerFlags) & kPlayerUsesPose) != kPlayerUsesPose) {
        x = load<float>(player + kPlayerX);
        y = 1.0f;
        z = load<float>(player + kPlayerZ);
    } else {
        uint32_t matrices;
        if ((load<uint32_t>(player + kPlayerPoseFlags) & load<uint32_t>(kPoseFlagMask)) != 0) {
            matrices = player;
        } else {
            matrices = load<uint32_t>(context.address + kContextProbe);
            call_game<void>(kProbePose, player, kPoseMask, load<float>(player + kPlayerAnimTime));
        }
        vu::load_matrix(matrices + kSlotMatrices + kPoseMatrix);
        const vu::Vec4 point = vu::transform({0.0f, 0.0f, kPointDepth, 1.0f});
        vu::set_column(3, point);
        g_cpu.fr.f[4] = point.x;
        g_cpu.fr.f[5] = point.y;
        g_cpu.fr.f[6] = point.z;
        g_cpu.fr.f[7] = point.w;
        x = point.x;
        y = point.y;
        z = point.z;
    }
    const uint32_t ring = load<uint32_t>(context.address + kContextRing);
    call_game<void>(kRingReset, ring, x, y, z);
    call_game<void>(kEventClear, load<uint32_t>(context.address + kContextRing),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerOwner))));
}

// Advances the animation probe of a player towards the ball: the probe record in the player's motion record (+628)
// is stepped from the player's heading (+44) turned by a signed amount (the 16-bit size of the motion's word +648,
// negated when bit 1 of the player's flags is set) over 23 frames, aiming at the ball point of the match state. Once
// the player's animation time (+1184) is past 23 frames the ring is reset at the pose point as well.
void player_probe_toward_ball(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerObject = 68;            // s16: index into the context's object table
    constexpr uint32_t kContextObjects = 56;
    constexpr uint32_t kContextState = 4;
    constexpr uint32_t kStateBall = 14488;            // word: the ball record (x at +8, z at +16)
    constexpr uint32_t kBallX = 8, kBallZ = 16;
    constexpr uint32_t kPlayerMotion = 3328;
    constexpr uint32_t kPlayerHeading = 44;
    constexpr uint32_t kMotionStep = 648;             // word
    constexpr uint32_t kMotionProbe = 628;            // embedded probe record
    constexpr uint32_t kAdvanceToLimit = 0x0C068308;  // player_probe_advance_to_anim_limit(probe, player, heading, ...)
    constexpr uint32_t kApplyPoseTransform = 0x0C0BB88C;   // player_apply_pose_xform(player)
    constexpr float kFrames = 23.0f;
    constexpr uint32_t kFrameBytes = 20 + 4;

    const float animationTime = load<float>(player + kPlayerAnimTime);
    {
        GuestFrame frame(kFrameBytes);
        // The object record named by the player is read but not used.
        (void)load<uint32_t>(load<uint32_t>(context.address + kContextObjects) +
                             4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerObject))));
        const uint32_t motion = load<uint32_t>(player + kPlayerMotion);

        const int32_t step = static_cast<int32_t>(load<uint32_t>(motion + kMotionStep));
        const uint32_t size = static_cast<uint16_t>(step >= 0 ? step : -step);
        const bool turnsBack = ((load<uint32_t>(player + 24) >> 1) & 1) != 0;
        const uint32_t heading = load<uint32_t>(player + kPlayerHeading) + (turnsBack ? 0u - size : size);

        const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateBall);
        call_game<void>(kAdvanceToLimit, motion + kMotionProbe, player, heading, kFrames, load<float>(ball + kBallX),
                        load<float>(ball + kBallZ));
    }
    if (animationTime > kFrames) tail_call_game<void>(kApplyPoseTransform, player);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BB88C, player_apply_pose_xform, game::match::player_apply_pose_xform)
VS2_GAME_FUNCTION(0x0C0BB9B4, player_probe_toward_ball, game::match::player_probe_toward_ball)
