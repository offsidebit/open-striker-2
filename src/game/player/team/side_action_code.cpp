// Two inputs of team_choose_action_code (action_code.cpp): whether the focus player is turned away from the goal near
// the opposing goal line, and the action code a side's options entry asks for in the current phase.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/zones/planar.h"
#include "sh4ctx.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1)
constexpr uint32_t kAction3031Step = 0x0C0BB574; // team_action_30_31_step(side, code) -> 1 when requested

constexpr uint32_t kPlayerTeam = 14;             // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiOwnEntry = 12, kAiOtherEntry = 13;  // s8: options entries of the player's and the other side
constexpr uint32_t kAiHeading = 124;             // s16
constexpr uint32_t kAiDistance = 252;            // float
constexpr uint32_t kAiCounter = 258;             // u16
constexpr uint32_t kAiStateRecord = 628;         // pointer: the AI state record, kind byte at +16
constexpr uint32_t kStateKind = 16;

constexpr uint32_t kTeamSign = 72;               // float: +-1, the side of the goal the team attacks
constexpr uint32_t kTeamDirection = 76;          // float: the team's playing direction along x
constexpr uint32_t kTeamAheadCode = 60, kTeamBehindCode = 61;  // s8: zone codes beyond / short of the line
constexpr uint32_t kTeamFrontX = 744;            // float: a point in front of the goal
constexpr uint32_t kTeamTargetX = 752;           // float: the goal the team attacks

constexpr uint32_t kOptionsMode = 9;             // u8
constexpr uint32_t kOptionsEntries = 36, kOptionsEntryBytes = 36;
constexpr uint32_t kEntryKind = 8;               // s8
constexpr uint32_t kEntryLevel = 14;             // u8
constexpr uint32_t kStateFocusPlayer = 176;      // word in the match state: player number

uint32_t team_of(ContextPointer context, uint32_t player) {
    return MatchContext(context).team(load<int8_t>(player + kPlayerTeam));
}

}  // namespace

// team_kicker_busy_check @0C0BB00E: 1 when `player` is near the goal he attacks and turned away from it. Near: within
// 9.1 of the centre line in z, and beyond the team's target x + 2 * direction in the zone code sense (code 2); with
// the AI state kind 7 or 1 also within 4.285 in z and beyond target x + direction / 2. Turned away: the direction to
// the point in front of the goal differs from the AI heading by more than 5461 (30 degrees). The direction is taken
// with the context's direction routine on (front x - x, z - z) - the original subtracts the player's z from itself -
// once for the sign of the difference and again for its size.
int32_t team_kicker_busy_check(uint32_t player, ContextPointer context) {
    constexpr float kNearZ = 0x1.233332p+3f;         // 9.0999994 (0x41119999)
    constexpr float kCloseZ = 0x1.123d7p+2f;         // 4.285 (0x40891EB8)
    constexpr float kNearLine = 2.0f, kCloseLine = 0.5f;
    constexpr int8_t kBeyondCode = 2;
    constexpr uint8_t kKindA = 7, kKindB = 1;
    constexpr uint32_t kTurnedAway = 5461;
    GuestFrame frame(20);   // r11..r13, fr15 and pr
    const auto beyond_line = [&](uint32_t team, float factor) {
        const float line = factor * load<float>(team + kTeamDirection) + load<float>(team + kTeamTargetX);
        const int8_t code = load<float>(player + kPlayerX) > line ? load<int8_t>(team + kTeamAheadCode)
                                                                  : load<int8_t>(team + kTeamBehindCode);
        return code == kBeyondCode;
    };

    const uint32_t team = team_of(context, player);
    if (!(kNearZ > std::fabs(load<float>(player + kPlayerZ)))) return 0;
    if (!beyond_line(team, kNearLine)) return 0;
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint8_t kind = load<uint8_t>(load<uint32_t>(ai + kAiStateRecord) + kStateKind);
    const uint32_t ownTeam = team_of(context, player);
    if (kind == kKindA || kind == kKindB) {
        if (!(kCloseZ > std::fabs(load<float>(player + kPlayerZ)))) return 0;
        if (!beyond_line(ownTeam, kCloseLine)) return 0;
    }
    const auto heading_gap = [&] {
        const float z = load<float>(player + kPlayerZ);
        const float x = load<float>(player + kPlayerX);
        const int16_t angle =
            static_cast<int16_t>(context_angle(context, load<float>(ownTeam + kTeamFrontX) - x, z - z));
        return static_cast<int16_t>(static_cast<uint16_t>(angle) - load<int16_t>(ai + kAiHeading));
    };
    const int16_t gap = heading_gap() >= 0 ? heading_gap() : static_cast<int16_t>(-heading_gap());
    return static_cast<uint16_t>(gap) > kTurnedAway ? 1 : 0;
}

// team_side_action_code @0C0B6F9C: the action code the options entry of `side` asks for, or -1. The entry's kind
// (+8) selects the rule; the inputs are the phase (the focus player number mod 11, plus 1 for kind 0), a roll of
// 0..99 (rand_float_abs, drawn on every call), whether both sides are human (options mode 2), the gap between the
// two entries' levels (+14), whether the focus player is in the team's attacking zone (zone code 3 beyond 51 *
// sign), the AI distance (+252) and the focus player's distance from the corner at (52 * sign, -33.5). Kind 37 may
// ask team_action_30_31_step to request code 31, and counts its code-4 answers in the side's word at 0C2C0248.
int32_t team_side_action_code(uint32_t side, ContextPointer context) {
    constexpr int32_t kNoCode = -1;
    constexpr int32_t kPhases = 11;
    constexpr uint8_t kBothHuman = 2, kModeOne = 1;
    constexpr int8_t kAttackingCode = 3;
    constexpr float kCornerX = 52.0f, kCornerZ = 33.5f;   // the corner is at (52 * sign, -33.5)
    constexpr float kZoneLine = 51.0f;
    constexpr float kRollScale = 100.0f;
    constexpr float kNear = 7.5f, kClose = 15.0f, kCornerNear = 40.0f;
    constexpr uint32_t kSideFlags = 0x0C2C023C;       // word per side
    constexpr uint32_t kSideWord244 = 0x0C2C0244;     // word
    constexpr uint32_t kSideCounts = 0x0C2C0248;      // s32 per side: code-4 answers of kind 37
    constexpr int32_t kRepeatedCount = 5;
    constexpr uint32_t kRequestedCode = 31;

    // r8..r13, fr12, fr14, fr15, pr and 16 bytes of locals.
    GuestFrame frame(56);
    const uint32_t sideIndex = side & 0xFF;
    const MatchContext ctx(context);
    const auto focus_number = [&] { return load<int32_t>(ctx.state() + kStateFocusPlayer); };
    const auto options = [&] { return context_word(context, kCtxOptions); };
    const auto entry = [&](uint32_t index) { return options() + kOptionsEntries + kOptionsEntryBytes * index; };

    const int32_t phase = game_mod(focus_number(), kPhases) + 1;
    const uint32_t team = ctx.team(static_cast<int32_t>(sideIndex));
    const uint32_t focus = ctx.player(focus_number());
    const uint32_t ai = load<uint32_t>(focus + kPlayerAi);
    const float aiDistance = load<float>(ai + kAiDistance);
    const float cornerDistance =
        planar_distance(load<float>(focus + kPlayerX) - load<float>(team + kTeamSign) * kCornerX,
                        load<float>(focus + kPlayerZ) + kCornerZ);
    const int32_t levelGap = load<uint8_t>(entry(signed_index(load<int8_t>(ai + kAiOwnEntry))) + kEntryLevel) -
                             load<uint8_t>(entry(signed_index(load<int8_t>(ai + kAiOtherEntry))) + kEntryLevel);
    const bool bothHuman = load<uint8_t>(options() + kOptionsMode) == kBothHuman;
    const int32_t roll = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * kRollScale));
    const int8_t zone = load<float>(focus + kPlayerX) > load<float>(team + kTeamSign) * kZoneLine
                            ? load<int8_t>(team + kTeamAheadCode)
                            : load<int8_t>(team + kTeamBehindCode);
    const bool attacking = zone == kAttackingCode;
    const auto mode_one = [&] { return load<uint8_t>(options() + kOptionsMode) == kModeOne; };
    const auto own_level = [&] { return load<uint8_t>(entry(sideIndex) + kEntryLevel); };
    const auto request_31 = [&] {
        const uint32_t signedSide = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(side)));
        return call_game<int32_t>(kAction3031Step, signedSide, kRequestedCode) == 1;
    };

    switch (load<int8_t>(entry(sideIndex) + kEntryKind)) {
        case 0:
            switch (phase) {
                case 2: return attacking ? 12 : kNoCode;
                case 8:
                    if (bothHuman && kClose > aiDistance) return 4;
                    return roll >= 50 ? 25 : 7;
                case 9:
                    if (kNear > aiDistance && levelGap == 0) return 1;
                    if (!(kClose > aiDistance)) return kNoCode;
                    return levelGap >= 0 ? kNoCode : 1;
                case 11:
                    if (!attacking) return kNoCode;
                    if (bothHuman) return 15;
                    if (levelGap != 1) return kNoCode;
                    if (mode_one()) return 15;
                    return own_level() >= 2 ? 15 : kNoCode;
                default: return kNoCode;
            }
        case 23: return phase == 10 && attacking ? 15 : kNoCode;
        case 1:
            if (levelGap != 1) return kNoCode;
            return own_level() >= 2 ? 18 : kNoCode;
        case 14:
            if (bothHuman) return 20;
            if (!mode_one() || levelGap != 1) return kNoCode;
            return 20;
        case 4: return bothHuman ? 29 : kNoCode;
        case 37:
            switch (game_mod(focus_number(), kPhases)) {
                case 5:
                case 6:
                case 7:
                    if (bothHuman) {
                        if (roll < 33) return 18;
                        return roll >= 66 ? 15 : 20;
                    }
                    return request_31() && roll < 30 ? 31 : 29;
                case 4: {
                    if (load<int32_t>(kSideFlags + 4 * sideIndex) == 1) {
                        if (bothHuman) return 25;
                        return roll >= 50 ? 20 : 25;
                    }
                    const uint32_t count = kSideCounts + 4 * sideIndex;
                    int32_t code;
                    if (load<int32_t>(count) >= kRepeatedCount) {
                        code = roll < 10 ? 18 : roll < 20 ? 20 : roll < 30 ? 14 : 5;
                    } else {
                        code = kClose > aiDistance ? 4 : 15;
                    }
                    if (code == 4) store<int32_t>(count, load<int32_t>(count) + 1);
                    return code;
                }
                case 2: return bothHuman ? 20 : kNoCode;
                case 8:
                    if (bothHuman || roll >= 30) return 14;
                    return request_31() ? 31 : 14;
                case 9:
                    if (bothHuman) return 14;
                    if (levelGap >= 1 && load<uint16_t>(ai + kAiCounter) == 1 && kCornerNear > cornerDistance) {
                        return attacking ? 2 : kNoCode;
                    }
                    return attacking ? 15 : kNoCode;
                case 10:
                    if (load<int32_t>(kSideFlags + 4 * sideIndex) == 1) return bothHuman ? 17 : 5;
                    if (load<uint32_t>(kSideWord244) != 0) return 19;
                    return attacking ? 12 : 25;
                default: return kNoCode;
            }
        default: return kNoCode;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BB00E, team_kicker_busy_check, game::player::team_kicker_busy_check)
VS2_GAME_FUNCTION(0x0C0B6F9C, team_side_action_code, game::player::team_side_action_code)
