// The ball against the advertising boards around the pitch: each zone tests the ball's position against a table of
// x bands and, inside one, lets ball_rebound_box (ball_rebound.cpp) bounce it off that stretch of boards.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReboundBox = 0x0C0735BC;   // ball_rebound_box(ball, kind, half width, height, depth); uses r14
constexpr uint32_t kBoardKind = 1;

// The ball's position on the pitch plane, as far as the zones read it.
class BallPosition : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float x() const { return load<float>(at(44)); }
    float z() const { return load<float>(at(52)); }
};

// Lower and upper bound of an x band (8 bytes): the upper bound comes first.
class XBand : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 8;
    float upper() const { return load<float>(at(0)); }
    float lower() const { return load<float>(at(4)); }
};

}  // namespace

// Zone B: beyond |z| = 41.1, four x bands of (upper, lower) bounds at 0C192800; the first band with
// lower <= |x| <= upper bounces the ball off a box of half width 100,
// height 1.35 and depth 41.1.
void ball_rebound_board_zone_table_b(uint32_t ball) {
    constexpr float kZoneDepth = 41.0999985f;   // 0x42246666
    constexpr float kHalfWidth = 100.0f;
    constexpr float kBoardHeight = 1.3499999f;   // 0x3FACCCCC
    constexpr uint32_t kBands = 0x0C192800, kBandCount = 4;
    constexpr uint32_t kFrameBytes = 28;   // saved r11-r13, fr13-fr15 and pr
    if (!(std::fabs(BallPosition(ball).z()) > kZoneDepth)) return;
    for (uint32_t band = 0; band < kBandCount; ++band) {
        const XBand bounds(kBands + band * XBand::kBytes);
        if (std::fabs(BallPosition(ball).x()) > bounds.upper()) continue;
        if (bounds.lower() > std::fabs(BallPosition(ball).x())) continue;
        GuestFrame frame(kFrameBytes);
        call_game(kReboundBox, ball, kBoardKind, kHalfWidth, kBoardHeight, kZoneDepth);
        return;
    }
}

// Zone C: unless |x| < 52.5 and |z| < 34, the first of four x bands of (upper, lower) bounds at 0C12C1A0 that
// contains |x| bounces the ball off a box of half width 100, height 1.24 and depth 40; then, with |z| below 7.34 or
// within (8.2, 30.6), a box of half width 60.5, height 1.24 and depth 100 follows as a tail call.
void ball_rebound_board_zone_table_c_with_goal_strip(uint32_t ball) {
    constexpr float kInnerX = 52.5f, kInnerZ = 34.0f;
    constexpr float kBandDepth = 40.0f;
    constexpr float kHalfWidth = 100.0f;
    constexpr float kBoardHeight = 0x1.3D70A2p+0f;   // 1.2399999 (0x3F9EB851)
    constexpr float kNearZ = 0x1.D5C28Ep+2f;        // 7.3399997 (0x40EAE147)
    constexpr float kStripFromZ = 0x1.066666p+3f;   // 8.1999998 (0x41033333)
    constexpr float kStripToZ = 0x1.E99998p+4f;     // 30.599998 (0x41F4CCCC)
    constexpr float kStripHalfWidth = 60.5f, kStripDepth = 100.0f;
    constexpr uint32_t kBands = 0x0C12C1A0, kBandCount = 4;
    constexpr uint32_t kFrameBytes = 28;   // saved r11-r13, fr13-fr15 and pr
    if (kInnerX > std::fabs(BallPosition(ball).x()) && kInnerZ > std::fabs(BallPosition(ball).z())) {
        return;
    }
    for (uint32_t band = 0; band < kBandCount; ++band) {
        const XBand bounds(kBands + band * XBand::kBytes);
        if (std::fabs(BallPosition(ball).x()) > bounds.upper()) continue;
        if (bounds.lower() > std::fabs(BallPosition(ball).x())) continue;
        GuestFrame frame(kFrameBytes);
        call_game(kReboundBox, ball, kBoardKind, kHalfWidth, kBoardHeight, kBandDepth);
        break;
    }
    // Each test re-reads z, as the original does.
    if (!(kNearZ > std::fabs(BallPosition(ball).z()))) {
        if (!(std::fabs(BallPosition(ball).z()) > kStripFromZ)) return;
        if (!(kStripToZ > std::fabs(BallPosition(ball).z()))) return;
    }
    tail_call_game(kReboundBox, ball, kBoardKind, kStripHalfWidth, kBoardHeight, kStripDepth);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C075CDA, ball_rebound_board_zone_table_b, game::match::ball_rebound_board_zone_table_b)
VS2_GAME_FUNCTION(0x0C075DA4, ball_rebound_board_zone_table_c_with_goal_strip,
                  game::match::ball_rebound_board_zone_table_c_with_goal_strip)
