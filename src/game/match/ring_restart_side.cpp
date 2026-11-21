// Restart of the event ring for a set piece taken from a side point: the player's probe pose is evaluated at the
// player's animation time, a point 0.134 in front of (mode 8) or behind (other modes) the probe's pose is transformed
// by the pose matrix of the probe slot (one of two stored matrices), and the ring is begun at that point with the
// ring cleared for the player's slot. The context (r14) is the match context: +4 the event ring, +296 the probe
// record (64-byte slots from +1920). The pose matrix stays loaded in XMTRX, with the transformed point as its fourth
// column, as the original leaves it.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kProbePose = 0x0C0DA884;       // player_probe_pose(player, pose mask, time)
constexpr uint32_t kRingBegin = 0x0C070C16;       // match_ring_begin_at_point(ring, x, y, z)
constexpr uint32_t kEventClear = 0x0C0711A0;      // match_event_clear(ring, owner)

constexpr uint32_t kContextRing = 4;
constexpr uint32_t kContextProbe = 296;           // word: the probe record
constexpr uint32_t kProbeSlots = 1920;            // matrices of 64 bytes
constexpr uint32_t kProbeSideMatrix = 1216;       // offset from the slots: the matrix used for mode 8
constexpr uint32_t kProbeOtherMatrix = 1152;      // the matrix used otherwise
constexpr uint32_t kPlayerOwner = 12;             // s8: the player's slot, owner of the ring
constexpr uint32_t kPlayerAnimTime = 1184;        // float
constexpr uint32_t kOwnerRestarted = 45;          // u8 of the record in the first argument: set to 1
constexpr uint32_t kPoseMask = 0x00840000;
constexpr int32_t kSideMode = 8;
constexpr float kPointDepth = 0x1.129888p-3f;     // 0.13408, the sign picks the side

constexpr uint32_t kFrameBytes = 16 + 32;         // saved registers and the transformed point
}  // namespace

void ring_restart_at_side_point(uint32_t record, uint32_t player, int32_t mode, ContextPointer context) {
    vu::require_single_moves("ring_restart_at_side_point");
    GuestFrame frame(kFrameBytes);
    const uint32_t probe = load<uint32_t>(context.address + kContextProbe);
    call_game<void>(kProbePose, player, kPoseMask, load<float>(player + kPlayerAnimTime));

    // The pose matrix of the probe becomes the current matrix; the point is moved along its z axis.
    const bool side = mode == kSideMode;
    vu::load_matrix(probe + kProbeSlots + (side ? kProbeSideMatrix : kProbeOtherMatrix));
    const vu::Vec4 point = vu::transform({0.0f, 0.0f, side ? kPointDepth : -kPointDepth, 1.0f});
    vu::set_column(3, point);
    g_cpu.fr.f[0] = 1.0f;
    g_cpu.fr.f[1] = 0.0f;
    g_cpu.fr.f[2] = 0.0f;
    g_cpu.fr.f[3] = 1.0f;
    g_cpu.fr.f[4] = point.x;
    g_cpu.fr.f[5] = point.y;
    g_cpu.fr.f[6] = point.z;
    g_cpu.fr.f[7] = point.w;

    call_game<void>(kRingBegin, load<uint32_t>(context.address + kContextRing), point.x, point.y, point.z);
    call_game<void>(kEventClear, load<uint32_t>(context.address + kContextRing),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerOwner))));
    store<uint8_t>(record + kOwnerRestarted, 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C067778, match_ring_restart_at_side_point, game::match::ring_restart_at_side_point)
