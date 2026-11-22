// Keeping the ball inside the playing area: a moving ball that has strayed past the pitch edges is bounced back by
// two collision boxes of the ball rebound routine, the inner one for the pitch itself and the outer one around it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kReboundBox = 0x0C0735BC;  // ball_rebound_box(ball, kind, half width, height, depth); uses r14

constexpr uint32_t kBallX = 44, kBallZ = 52;  // floats: the ball's position on the pitch plane
constexpr uint32_t kBoxKind = 1;              // wall kind handed to the rebound routine

constexpr float kPitchLimitX = 59.5f;                        // the ball is past the pitch when |x| exceeds this ...
constexpr float kPitchLimitZ = 0x1.233332p+5f;               // ... or |z| exceeds this (36.4, 0x42119999)
constexpr float kInnerHeight = 0x1.35c28ep+0f;               // 1.21 (0x3F9AE147)
constexpr float kInnerDepth = 35.0f;
constexpr float kOuterHalfWidth = 100.0f, kOuterHeight = 3.0f;
constexpr uint32_t kFrameBytes = 12;                         // saved register, saved fr15 and the return address

}  // namespace

// ball_rebound_pitch_edges @0C075D4C: does nothing while the ball is inside |x| <= 59.5 and |z| <= 36.4 (a NaN
// position counts as inside). Otherwise rebounds it off the pitch box (half width 59.5, depth 35) and then, as the
// final tail call, off the outer box (half width 100, depth 36.4). The original keeps the 59.5 limit in fr15, a
// register it restores before returning.
void ball_rebound_pitch_edges(uint32_t ball) {
    const uint32_t savedFr15 = g_cpu.fr.u[15];
    g_cpu.fr.f[15] = kPitchLimitX;
    bool inside = false;
    if (!(std::fabs(load<float>(ball + kBallX)) > kPitchLimitX)) {
        inside = !(std::fabs(load<float>(ball + kBallZ)) > kPitchLimitZ);
    }
    if (!inside) {
        const GuestFrame frame(kFrameBytes);
        call_game<void>(kReboundBox, ball, kBoxKind, kPitchLimitX, kInnerHeight, kInnerDepth);
    }
    g_cpu.fr.u[15] = savedFr15;
    if (inside) return;
    tail_call_game<void>(kReboundBox, ball, kBoxKind, kOuterHalfWidth, kOuterHeight, kPitchLimitZ);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C075D4C, ball_rebound_pitch_edges, game::player::ball_rebound_pitch_edges)
