// The heading window of a team-level record: narrows its limits (+0x64 upper, +0x66 lower) so they do not exclude
// any of the team's players as seen from the record's point.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// The record points to its team (+0x00), whose words +0x08..+0x2F are the context player indices of its ten players.
// For every player but the team's named one (+0x318), the angle routine (context word +0x00) gives the direction from
// the record's point (+0x1C, +0x20) to the player's AI point (+0x1D0, +0x1D4) scaled by the team's +0x34; relative to
// the record's heading (+0x3E) and widened by 910 either way, it extends a window that starts at +-7281. Then either
// the lower limit is raised to the window's low end, when it is below it, or else the upper limit is lowered to the
// window's high end when it is above it. The window's low end moves only when a player is below it; its high end only
// when the same player is not (the game's own order of tests).
void team_fit_heading_window(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // r8..r13, fr14, fr15 and pr
    constexpr uint32_t kRecordTeam = 0x00;
    constexpr uint32_t kRecordX = 0x1C, kRecordZ = 0x20;
    constexpr uint32_t kRecordHeading = 0x3E;    // s16
    constexpr uint32_t kRecordUpper = 0x40;      // s16
    constexpr uint32_t kRecordLower = 0x42;      // s16
    constexpr uint32_t kTeamPlayers = 0x08, kTeamPlayersEnd = 0x30;
    constexpr uint32_t kTeamScale = 0x34;        // float
    constexpr uint32_t kTeamNamed = 0x318;       // word: a player index
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiX = 0x1D0, kAiZ = 0x1D4;
    constexpr int16_t kInitialHalfWidth = 7281;
    constexpr int32_t kMargin = 910;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = load<uint32_t>(record + kRecordTeam);
    int16_t low = -kInitialHalfWidth;
    int16_t high = kInitialHalfWidth;
    for (uint32_t slot = team + kTeamPlayers; slot < team + kTeamPlayersEnd; slot += 4) {
        const uint32_t ai = load<uint32_t>(match.player(static_cast<int32_t>(load<uint32_t>(slot))) + kPlayerAi);
        if (load<uint32_t>(slot) == load<uint32_t>(team + kTeamNamed)) continue;
        const float scale = load<float>(team + kTeamScale);
        const float pointX = scale * load<float>(ai + kAiX);
        const float pointZ = scale * load<float>(ai + kAiZ);
        const float dz = pointZ - load<float>(record + kRecordZ);
        const float dx = pointX - load<float>(record + kRecordX);
        const int32_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(context.address), dx, dz));
        const int32_t relative = static_cast<int16_t>(angle - load<int16_t>(record + kRecordHeading));
        const int16_t below = static_cast<int16_t>(relative - kMargin);
        const int16_t above = static_cast<int16_t>(relative + kMargin);
        if (below < low) {
            low = below;
        } else if (above > high) {
            high = above;
        }
    }
    if (load<int16_t>(record + kRecordLower) < low) {
        store<int16_t>(record + kRecordLower, low);
    } else if (load<int16_t>(record + kRecordUpper) > high) {
        store<int16_t>(record + kRecordUpper, high);
    }
}

// Sets the heading window of a team-level record (+0x40 upper, +0x42 lower, both relative to its heading +0x3E) from
// the record's point (+0x1C, +0x20) and its team (+0x00). Each limit is the direction from the point either to a
// point on a circle of radius 9 around a line at 50.5 times the team's direction float (+0x48 for the upper limit;
// for the lower one +0x4C, or the point's own x or the team's float +0x360 when the team's band bytes +60/+61 say
// so), or - when the band byte does not select the circle - a base angle of the team (+100 / +102) plus the
// direction (2.9, sqrt(72.59)) times a team factor (the integer part of +0x48 or +0x4C). For a team whose word +120
// is 1 and a record of kind 3 or 4 (+0x48 byte), the lower limit is instead the direction from the point to the
// origin and the upper limit the record's +0x3C. The two limits are swapped when the lower one is above the upper.
void team_set_heading_window(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 52;  // r8..r13, fr12..fr15, pr, MACL and one local
    constexpr uint32_t kRecordTeam = 0x00;
    constexpr uint32_t kRecordX = 0x1C, kRecordZ = 0x20;
    constexpr uint32_t kRecordAim = 0x3C;        // s16
    constexpr uint32_t kRecordHeading = 0x3E;    // s16
    constexpr uint32_t kRecordUpper = 0x40;      // s16
    constexpr uint32_t kRecordLower = 0x42;      // s16
    constexpr uint32_t kRecordKind = 0x48;       // u8
    constexpr uint32_t kTeamBandBeyond = 60, kTeamBandWithin = 61;  // s8
    constexpr uint32_t kTeamFactors = 64;        // floats; +72 and +76 are the direction floats
    constexpr uint32_t kTeamDirectionX = 72, kTeamDirectionZ = 76;
    constexpr uint32_t kTeamUpperBase = 100, kTeamLowerBase = 102;  // s16
    constexpr uint32_t kTeamCentreMode = 120;    // word
    constexpr uint32_t kTeamLimitX = 864;        // float
    constexpr float kLineDistance = 50.5f;
    constexpr float kRadiusSquared = 72.59f;     // 0x42912E14
    constexpr float kCircleSquared = 81.0f;
    constexpr float kMinSquared = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94)
    constexpr float kPostDirectionX = 0x1.733332p+1f;  // 2.9 (0x40399999)
    constexpr int8_t kBandCircle = 2, kBandLine = 3;

    const SavedMacl savedMacl;  // the original saves MACL around its multiplications and calls
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(record + kRecordTeam);
    const auto band_code = [team, record](float limit) {
        return load<float>(record + kRecordX) > limit ? load<int8_t>(team + kTeamBandBeyond)
                                                      : load<int8_t>(team + kTeamBandWithin);
    };
    const auto angle_to = [context](float dx, float dz) {
        return static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(context.address), dx, dz));
    };
    // The z offset of the circle of radius 9 at the x offset dx (0 outside it).
    const auto circle_offset = [](float dx) {
        const float dxSquared = dx * dx;
        if (kMinSquared > -dxSquared + kCircleSquared) return 0.0f;
        return std::sqrt(kCircleSquared - dxSquared);
    };
    // The direction to the circle point on the far side of the line from the record's point.
    const auto circle_angle = [&](float lineX) {
        const float offset = circle_offset(load<float>(record + kRecordX) - lineX);
        const float z = load<float>(record + kRecordZ);
        const float target = z + (0.0f > z ? offset : -offset);
        return angle_to(lineX - load<float>(record + kRecordX), target - z);
    };
    // A base angle plus the fixed direction times the integer part of a team factor.
    const auto factor_angle = [&](uint32_t factor, uint32_t base, float radius) {
        const uint32_t scale = op_ftrc(load<float>(team + kTeamFactors + 4 * factor));
        const uint32_t direction = static_cast<uint32_t>(angle_to(kPostDirectionX, radius));
        return (direction & 0xFFFF) * (scale & 0xFFFF) + static_cast<uint32_t>(load<int16_t>(team + base));
    };

    const float upperLineX = load<float>(team + kTeamDirectionX) * kLineDistance;
    float lowerLineX = load<float>(team + kTeamDirectionZ) * kLineDistance;
    const int8_t lineCode = lowerLineX > load<float>(team + kTeamLimitX) ? load<int8_t>(team + kTeamBandBeyond)
                                                                         : load<int8_t>(team + kTeamBandWithin);
    if (lineCode == kBandLine) {
        lowerLineX = band_code(load<float>(team + kTeamLimitX)) == kBandLine ? load<float>(record + kRecordX)
                                                                             : load<float>(team + kTeamLimitX);
    }
    // The original takes this square root afresh before every use.
    const float radius = std::sqrt(kRadiusSquared);

    uint32_t upper;
    if (band_code(radius * load<float>(team + kTeamDirectionZ) + upperLineX) == kBandCircle) {
        upper = static_cast<uint32_t>(static_cast<int32_t>(circle_angle(upperLineX)));
    } else {
        upper = factor_angle(0.0f > load<float>(record + kRecordZ) ? 3 : 2, kTeamUpperBase, radius);
    }
    uint32_t lower;
    if (band_code(radius * load<float>(team + kTeamDirectionX) + lowerLineX) == kBandLine) {
        lower = static_cast<uint32_t>(static_cast<int32_t>(circle_angle(lowerLineX)));
    } else {
        lower = factor_angle(0.0f > load<float>(record + kRecordZ) ? 2 : 3, kTeamLowerBase, radius);
    }

    const uint8_t kind = load<uint8_t>(record + kRecordKind);
    if (load<uint32_t>(team + kTeamCentreMode) == 1 && (kind == 3 || load<uint8_t>(record + kRecordKind) == 4)) {
        const float zero = 0.0f;
        const float dz = -load<float>(record + kRecordZ) + zero;
        const float dx = -load<float>(record + kRecordX) + zero;
        const int32_t centre = angle_to(dx, dz);
        store<int16_t>(record + kRecordLower,
                       static_cast<int16_t>(centre - load<int16_t>(record + kRecordHeading)));
        store<int16_t>(record + kRecordUpper, static_cast<int16_t>(load<int16_t>(record + kRecordAim) -
                                                                   load<int16_t>(record + kRecordHeading)));
    } else {
        store<int16_t>(record + kRecordLower,
                       static_cast<int16_t>(lower - static_cast<uint32_t>(load<int16_t>(record + kRecordHeading))));
        store<int16_t>(record + kRecordUpper,
                       static_cast<int16_t>(upper - static_cast<uint32_t>(load<int16_t>(record + kRecordHeading))));
    }
    if (load<int16_t>(record + kRecordLower) > load<int16_t>(record + kRecordUpper)) {
        const int16_t oldLower = load<int16_t>(record + kRecordLower);
        store<int16_t>(record + kRecordLower, load<int16_t>(record + kRecordUpper));
        store<int16_t>(record + kRecordUpper, oldLower);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F0B5E, team_fit_heading_window, game::player::team_fit_heading_window)
VS2_GAME_FUNCTION(0x0C0F07F0, team_set_heading_window, game::player::team_set_heading_window)
