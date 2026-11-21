// Heading choice of the focus record (the record the context holds at +0x18, the point the play turns around).
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {

// Tries eleven headings spread evenly over the focus record's arc (from base +62 plus the low end +66, in tenths of
// the arc up to the high end +64) and keeps the one whose point 9 units out from the focus point (+28/+32) passes
// closest to any of the eleven players listed by the team of byte +9; the heading goes to +60 (the best distance only
// improves, starting from 1000). player_angle_abs_diff and team_update_aim_point then follow the new heading. Nothing
// happens while the word +120 of the team of byte +8 is 0.
void focus_choose_heading(uint32_t focus, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // five saved registers, pr, MACL and two local words
    constexpr uint32_t kFocusTeam = 8, kFocusOtherTeam = 9;  // u8: team indices
    constexpr uint32_t kFocusX = 28, kFocusZ = 32;
    constexpr uint32_t kFocusHeading = 60, kFocusBase = 62, kFocusHigh = 64, kFocusLow = 66;  // s16
    constexpr uint32_t kTeamGate = 120;                // word
    constexpr uint32_t kTeamList = 4, kTeamListEnd = 48;  // words: player indices
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr int32_t kSteps = 10;
    constexpr uint32_t kAngleAbsDiff = 0x0C0F0FF4;     // player_angle_abs_diff(focus)
    constexpr uint32_t kUpdateAimPoint = 0x0C0F1054;   // team_update_aim_point(focus)
    const float kStartDistance = 1000.0f;
    const float kReach = 9.0f;
    const float kEpsilon = float_from_bits(0x33D6BF94);  // 1e-7: below it the square root is skipped
    const MatchContext ctx(context);
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);

    const uint32_t otherTeam = ctx.team(load<uint8_t>(focus + kFocusOtherTeam));
    if (load<uint32_t>(ctx.team(load<uint8_t>(focus + kFocusTeam)) + kTeamGate) == 0) return;

    float best = kStartDistance;
    uint32_t heading = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(focus + kFocusHeading)));
    const int32_t arc = static_cast<int16_t>(load<int16_t>(focus + kFocusHigh) - load<int16_t>(focus + kFocusLow));
    const int32_t step = game_div(arc, kSteps);
    for (int32_t i = 0; i <= kSteps; ++i) {
        const uint32_t offset = multiply_u16(static_cast<uint32_t>(step), static_cast<uint32_t>(i));
        const uint32_t candidate = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(focus + kFocusBase))) +
                                   static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(focus + kFocusLow))) +
                                   offset;
        const math::SineCosine direction = math::fsca_sin_cos(candidate & 0xFFFF);
        const float x = kReach * direction.sin + load<float>(focus + kFocusX);
        const float z = kReach * direction.cos + load<float>(focus + kFocusZ);
        for (uint32_t entry = otherTeam + kTeamList; entry < otherTeam + kTeamListEnd; entry += 4) {
            const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(entry)));
            const float dz = load<float>(player + kPlayerZ) - z;
            const float dx = load<float>(player + kPlayerX) - x;
            const float sumSquares = dz * dz + dx * dx;
            const float distance = kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
            if (best > distance) {
                heading = candidate;
                best = distance;
            }
        }
    }
    store<uint16_t>(focus + kFocusHeading, static_cast<uint16_t>(heading));
    call_game<void>(kAngleAbsDiff, focus);
    call_game<void>(kUpdateAimPoint, focus);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EFACA, focus_choose_heading, game::player::focus_choose_heading)
