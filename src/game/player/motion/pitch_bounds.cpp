// Position tests against the pitch's lines: the side a shot is aimed at by the angle from the ball to a clamped
// goal-mouth point, the shift that puts players who cross the touch or goal line back, and the two rebound-box
// set-ups of a moving object near the goal frame.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kShiftPosition = 0x0C0DADE4;  // player_shift_position(player, dx, dz)
constexpr uint32_t kReboundBox = 0x0C0735BC;     // ball_rebound_box(object, kind, x, y, z)

constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kWorldLaneFlag = 14680;  // s8
constexpr uint32_t kWorldObject = 14488;    // pointer: the ball object (x +8, z +16)
constexpr float kGoalHalfWidth = 0x1.d47ae0p+1f;  // 3.66 (0x406A3D70)

// Players: x, z and the previous x, z.
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerPrevX = 1148, kPlayerPrevZ = 1156;

}  // namespace

// player_clamp_lateral_pos_3_66 @0C0F84AC: unless the world flag +14680 is set, classifies the angle from the ball
// to (self +32, self +36 clamped to the goal mouth +-3.66) against the u16 heading +44 of `other` into the shot side
// +84: by the self byte +88 above 3, 0 within 910 of it else 2 or 1 by the gap's sign; otherwise 1 unless the match
// state's word +184 is above 240, then 0 beyond 3640 else 2 or 1 by the sign.
void shot_side_by_angle(uint32_t self, uint32_t other, ContextPointer context) {
    // r13, pr and 24 bytes of locals: the world record, `other`, the vector (dx, dz, -1) and a spare word.
    const GuestFrame frame(32);
    store<uint32_t>(frame[4], other);
    if (load<int8_t>(context_word(context, kCtxWorld) + kWorldLaneFlag) != 0) return;
    float z;
    if (-kGoalHalfWidth > load<float>(self + 36))
        z = -kGoalHalfWidth;
    else if (load<float>(self + 36) > kGoalHalfWidth)
        z = kGoalHalfWidth;
    else
        z = load<float>(self + 36);
    const uint32_t world = context_word(context, kCtxWorld);
    const float x = load<float>(self + 32);
    store<uint32_t>(frame[0], world);
    const uint32_t ball = load<uint32_t>(world + kWorldObject);
    const float dz = z - load<float>(ball + 16);
    const float dx = x - load<float>(ball + 8);
    store<float>(frame[8], dx);
    store<float>(frame[12], dz);
    store<float>(frame[16], -1.0f);
    uint32_t angle;
    if (0.0f > load<float>(frame[16])) {
        constexpr float kNegativeZero = -0.0f;
        angle = static_cast<uint16_t>(static_cast<int16_t>(context_angle(
            context, load<float>(frame[8]) + kNegativeZero, load<float>(frame[12]) + kNegativeZero)));
    } else {
        angle = load<uint32_t>(frame[20]);
    }
    const int16_t gap = static_cast<int16_t>(angle - load<uint32_t>(load<uint32_t>(frame[4]) + 44));
    const uint32_t magnitude = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
    uint32_t side;
    if (load<uint8_t>(self + 88) > 3) {
        if (magnitude > 910)
            side = gap >= 0 ? 2 : 1;
        else
            side = 0;
    } else if (!(load<int32_t>(MatchContext(context).state() + 184) > 240)) {
        side = 1;
    } else if (magnitude >= 3640) {
        side = 0;
    } else {
        side = gap >= 0 ? 2 : 1;
    }
    store<uint32_t>(self + 84, side);
}

// player_shift_position_limits @0C07BB6A: for each of the 22 players beyond the goal line (|x| at least 52.5) that
// crossed it, or the line 54 beyond it, or the goal mouth's width, between the previous position (+1148, +1156) and
// the current one - exactly one of the two counting as "just past the goal line" -, shifts the player back by the
// length of the step: along z when the previous x was beyond 54 (toward the pitch side of z), else along x.
void shift_players_within_limits(ContextPointer context) {
    constexpr float kGoalLine = 52.5f, kOuterLine = 54.0f;
    constexpr float kTinyLength = 0x1.ad7f28p-24f;  // 0x33D6BF94
    // r8..r13, fr12..fr15 and pr.
    const GuestFrame frame(44);
    for (uint32_t offset = 0; offset < 88; offset += 4) {
        loop_back_edge(0x0C07BBB4);
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + offset);
        const float x = std::fabs(load<float>(player + kPlayerX));
        if (kGoalLine > x) continue;
        uint32_t before = 0;
        const float prevX = std::fabs(load<float>(player + kPlayerPrevX));
        if (prevX > kGoalLine) before = 1;
        if (prevX > kOuterLine) before |= 2;
        if (std::fabs(load<float>(player + kPlayerPrevZ)) > kGoalHalfWidth) before |= 4;
        const uint8_t old = static_cast<uint8_t>(before);
        if (old == 0) continue;
        uint32_t now = 1;
        if (x > kOuterLine) now = 3;
        if (std::fabs(load<float>(player + kPlayerZ)) > kGoalHalfWidth) now |= 4;
        const uint8_t current = static_cast<uint8_t>(now);
        if (!((current == 1 && old != 1) || (old == 1 && current != 1))) continue;

        const float dx = load<float>(player + kPlayerPrevX) - load<float>(player + kPlayerX);
        const float dz = load<float>(player + kPlayerPrevZ) - load<float>(player + kPlayerZ);
        const float lengthSquared = dx * dx + dz * dz;
        float length = kTinyLength > lengthSquared ? 0.0f : std::sqrt(lengthSquared);
        const float negative = -length;
        if ((old & 2) != 0) {
            if (0.0f > load<float>(player + kPlayerZ)) length = negative;
            call_game(kShiftPosition, player, load<float>(player + kPlayerPrevX) - load<float>(player + kPlayerX),
                      length);
        } else {
            if (load<float>(player + kPlayerX) > 0.0f) length = negative;
            call_game(kShiftPosition, player, length,
                      load<float>(player + kPlayerPrevZ) - load<float>(player + kPlayerZ));
        }
    }
}

// player_rebound_box_setup @0C075ED0: for an object outside the box 52.5 x 34 (+44, +52), the first z band of the
// table 0C12C1C0 holding |z| gives a rebound box of kind 1 (60.5, 1.24, 100).
void rebound_box_setup(uint32_t object, ContextPointer context) {
    constexpr uint32_t kBands = 0x0C12C1C0;  // two {low, high} float pairs
    constexpr float kHeight = 0x1.3d70a2p+0f;  // 1.24 (0x3F9EB851)
    if (52.5f > std::fabs(load<float>(object + 44)) && 34.0f > std::fabs(load<float>(object + 52))) return;
    // r11..r13, fr13..fr15 and pr.
    const GuestFrame frame(28);
    for (int32_t band = 0;;) {
        const uint32_t entry = kBands + 8 * static_cast<uint32_t>(band);
        if (!(load<float>(entry) > std::fabs(load<float>(object + 52))) &&
            !(std::fabs(load<float>(object + 52)) > load<float>(entry + 4))) {
            call_game(kReboundBox, object, 1, 60.5f, kHeight, 100.0f, context);
            band = 2;
        }
        ++band;
        if (band >= 2) break;
        loop_back_edge(0x0C075F0E);
    }
}

// player_rebound_box_wide_bounds @0C076430: for an object outside the box 52.5 x 34 (+44, +52): beyond the goal
// line (|x| over 61.34, the previous |x| +32 not) a rebound box of kind 1 below height 1.65, else kind 2 at 5.24;
// otherwise, coming over the far line (z and the previous z +40 not below -41.14), kind 1 at 1.4 when |x| is inside
// one of the four bands of 0C12C180 and the height +48 is below 1.4, else kind 3 at 4.866 when below that. The box
// is (61.25, height, 41.25).
void rebound_box_wide_bounds(uint32_t object, ContextPointer context) {
    constexpr float kLineX = 0x1.eaaff4p+5f;    // 61.336 (0x427557FA)
    constexpr float kBoxX = 61.25f, kBoxZ = 41.25f;
    constexpr float kLowHeight = 1.65f;         // 0x3FD33333
    constexpr float kHighHeight = 5.24f;        // 0x40A7AE14
    constexpr float kFarLine = -0x1.49165cp+5f;  // -41.136 (0xC2248B2E)
    constexpr float kBandHeight = 1.4f;         // 0x3FB33333
    constexpr float kTopHeight = 0x1.376c8ap+2f;  // 4.866 (0x409BB645)
    constexpr uint32_t kBands = 0x0C12C180, kBandsEnd = kBands + 32;
    if (52.5f > std::fabs(load<float>(object + 44)) && 34.0f > std::fabs(load<float>(object + 52))) return;
    if (std::fabs(load<float>(object + 44)) > kLineX && !(std::fabs(load<float>(object + 32)) > kLineX)) {
        if (kLowHeight > load<float>(object + 48))
            tail_call_game(kReboundBox, object, 1, kBoxX, kLowHeight, kBoxZ, context);
        else
            tail_call_game(kReboundBox, object, 2, kBoxX, kHighHeight, kBoxZ, context);
        return;
    }
    if (!(kFarLine > load<float>(object + 52))) return;
    if (kFarLine > load<float>(object + 40)) return;
    for (uint32_t entry = kBands; entry < kBandsEnd;) {
        if (std::fabs(load<float>(object + 44)) > load<float>(entry) &&
            load<float>(entry + 4) > std::fabs(load<float>(object + 44)) && kBandHeight > load<float>(object + 48)) {
            tail_call_game(kReboundBox, object, 1, kBoxX, kBandHeight, kBoxZ, context);
            return;
        }
        entry += 8;
        if (entry >= kBandsEnd) break;
        loop_back_edge(0x0C0764C2);
    }
    if (kTopHeight > load<float>(object + 48)) tail_call_game(kReboundBox, object, 3, kBoxX, kTopHeight, kBoxZ, context);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F84AC, player_clamp_lateral_pos_3_66, game::player::shot_side_by_angle)
VS2_GAME_FUNCTION(0x0C07BB6A, player_shift_position_limits, game::player::shift_players_within_limits)
VS2_GAME_FUNCTION(0x0C075ED0, player_rebound_box_setup, game::player::rebound_box_setup)
VS2_GAME_FUNCTION(0x0C076430, player_rebound_box_wide_bounds, game::player::rebound_box_wide_bounds)
