// Places a player (`placed`) relative to another (`anchor`) by polar offsets that blend between a table position
// and the placed player's own distance as a clock (float +1184, between 1 and 30) runs down. The context (r14) is a
// ContextPointer whose first word is the game's angle routine (dx, dz -> 16-bit angle).
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOffsetTable = 0x0C192634;     // 8-byte rows {x, z}: the offset at clock value 1..30
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;     // math_polar_offset16(angle, &out_x, &out_z, base_x, base_z, radius)

constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerClock = 1184;           // float
constexpr uint32_t kPlayerHeading = 44;           // word

}  // namespace

// ai_blend_offset @0C068DBA: for a clock in [1, 30] reads the table row for its whole part, shifts it by -0.4 (clock
// >= 19) or by -0.4 * clock / 18 (below 19), and places `placed`: first at the offset's length from `anchor` in
// the direction of the angle routine on the shifted row (added to or subtracted from the anchor's heading,
// `reverse` selects the sign). While the clock is below 30 a second offset from the placed player's own position
// toward that spot, scaled by clock / 30, refines it. Finally the placed player gets the anchor's heading.
void blend_offset(uint32_t anchor, uint32_t placed, uint32_t reverse, ContextPointer context) {
    constexpr float kClockMax = 30.0f;
    constexpr float kClockMin = 1.0f;
    constexpr float kRampStart = 19.0f;
    constexpr float kRampLength = 18.0f;
    constexpr float kRampShift = 0x1.999998p-2f;    // game value 0.399999976 (0x3ECCCCCC)
    constexpr float kCoincident = 0x1.ad7f28p-24f;  // game value 9.99999994e-08

    GuestFrame frame(40);  // three saved registers, four saved floats, the return address and two output floats
    const float clock = load<float>(placed + kPlayerClock);
    if (clock > kClockMax) return;
    if (kClockMin > clock) return;

    const uint32_t row = kOffsetTable + 8 * static_cast<uint32_t>(op_ftrc(clock) - 1);
    const float row_b = load<float>(row + 4);
    const float row_a = kRampStart > clock ? load<float>(row) - clock * kRampShift / kRampLength
                                           : load<float>(row) + -kRampShift;
    const float squared = (0.0f - row_a) * (0.0f - row_a) + (0.0f - row_b) * (0.0f - row_b);
    const float length = kCoincident > squared ? 0.0f : std::sqrt(squared);

    const uint32_t angle_routine = load<uint32_t>(context.address);
    const int32_t routine_angle = static_cast<int16_t>(call_game<int32_t>(angle_routine, row_b, row_a));
    const uint32_t heading = load<uint32_t>(anchor + kPlayerHeading);
    const uint32_t angle = reverse != 0 ? heading - static_cast<uint32_t>(routine_angle)
                                        : heading + static_cast<uint32_t>(routine_angle);
    call_game<void>(kPolarOffset, angle & 0xFFFF, frame[0], frame[4], load<float>(anchor + kPlayerX),
                    load<float>(anchor + kPlayerZ), length);

    if (kClockMax > clock) {
        const float dx = load<float>(placed + kPlayerX) - load<float>(frame[0]);
        const float dz = load<float>(placed + kPlayerZ) - load<float>(frame[4]);
        const float squared_b = dx * dx + dz * dz;
        const float gap = kCoincident > squared_b ? 0.0f : std::sqrt(squared_b);
        const float to_z = load<float>(frame[4]) - load<float>(placed + kPlayerZ);
        const float to_x = load<float>(frame[0]) - load<float>(placed + kPlayerX);
        const int32_t second = static_cast<int16_t>(call_game<int32_t>(angle_routine, to_x, to_z));
        const float fraction = clock / kClockMax;
        call_game<void>(kPolarOffset, static_cast<uint32_t>(second) & 0xFFFF, frame[0], frame[4],
                        load<float>(placed + kPlayerX), load<float>(placed + kPlayerZ), gap * fraction);
    }
    store<float>(placed + kPlayerX, load<float>(frame[0]));
    store<float>(placed + kPlayerZ, load<float>(frame[4]));
    store<uint32_t>(placed + kPlayerHeading, load<uint32_t>(anchor + kPlayerHeading) & 0xFFFF);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C068DBA, ai_blend_offset, game::player::blend_offset)
