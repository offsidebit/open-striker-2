// The situation code an AI record keeps for its player relative to the ball (stored by the caller in the record's
// byte +282). It is derived from the eight-way action codes of two directions of the player's profile record, the
// arc tests of those directions against the team record, and the positions of the player and the ball.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kEntryCodeBlocked = 0x0C0B1088;    // ai_entry_code_blocked(player) -> 0 or 1
constexpr uint32_t kSlotCodeIsTwo = 0x0C0B10BE;       // ai_slot_code_is_two(side, value, scale_check) -> 0 or 1
constexpr uint32_t kActionCodeFromAngle = 0x0C0B1DF8;  // player_action_code_from_angle(side, angle) -> 0..7
constexpr uint32_t kClassifyAction = 0x0C0B1D92;      // ball_classify_action(side, angle) -> class 0..4
constexpr uint32_t kAngleInsideArc = 0x0C102404;      // player_angle_inside_arc(team, angle, side, degrees)
constexpr uint32_t kOutsideWindow = 0x0C072030;       // match_position_outside_window(world, side) -> 0 or 1

// Saved r8..r13, fr15 and pr, plus 44 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 4 + 4 + 44;

// The AI record.
constexpr uint32_t kAiAngle = 148;      // word: a direction angle tested against the team's arc
constexpr uint32_t kAiEnabled = 252;    // word: zero skips the main chain of tests
constexpr uint32_t kAiSlotGate = 276;   // word: with the slot code 2 set, the situation is 0

// The player record.
constexpr uint32_t kPlayerSide = 14;        // s8: index of the player's team record in the match context
constexpr uint32_t kPlayerPosition = 1144;  // float: signed position along the pitch

// The profile record the player's word +0xD00 points to.
constexpr uint32_t kProfileMode = 176;      // byte: 0, 2, 3 select the codes below
constexpr uint32_t kProfileModeB = 178;     // byte: 2 or 3 allow code 7 in the last test
constexpr uint32_t kProfileAngleA = 660;    // word: first direction angle
constexpr uint32_t kProfileAngleB = 680;    // word: second direction angle

// The team record: the code byte compared with the blocked flag, for the two halves of the pitch.
constexpr uint32_t kTeamCodePositive = 58, kTeamCodeNegative = 59;  // s8

// The world record's ball object and its two ground coordinates.
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16;

constexpr float kArcDegrees = 5.0f;
constexpr float kBallSideLimit = 12.0f;
constexpr float kPlayerFarLimit = 14.0f;
constexpr float kPlayerNearLimit = 10.0f;

}  // namespace

// Situation code 0..8 for `player` handled by the AI record `ai`:
//  * 0 at once when the slot code test holds and the AI's +276 is set;
//  * with the AI's +252 set, the first matching pattern of the two direction codes (and the blocked flag) decides:
//    8, 7 or 2 by the profile mode when the directions point one way (8 needs the ball wide of the window and the
//    second direction outside the team's arc), 2 or 7 when the ball is central, 3 or 4/5 when the player is far
//    up the pitch with the first direction outside the arc, 7 when the player is near the centre line;
//  * otherwise 1 when both direction classes are 4 or both are 1, 6 for the last pattern with the AI's direction
//    outside the arc, else 0.
int32_t pass_state_code(uint32_t ai, uint32_t player, ContextPointer context) {
    const MatchContext match(context);
    // The side byte is re-read before every call: a callee may change it.
    const auto side = [player] { return static_cast<int32_t>(load<int8_t>(player + kPlayerSide)); };
    const uint32_t team = match.team(side());
    const uint32_t profile = load<uint32_t>(player + Player::kTeamPointer);
    const auto ball = [&match] { return load<uint32_t>(match.world() + kWorldBall); };

    const GuestFrame frame(kFrameBytes);
    const uint8_t blocked = static_cast<uint8_t>(call_game<uint32_t>(kEntryCodeBlocked, player));
    const uint8_t mode = load<uint8_t>(profile + kProfileMode);
    const uint8_t modeB = load<uint8_t>(profile + kProfileModeB);
    const uint8_t codeA = static_cast<uint8_t>(
        call_game<uint32_t>(kActionCodeFromAngle, side(), load<uint32_t>(profile + kProfileAngleA)));
    const uint8_t codeB = static_cast<uint8_t>(
        call_game<uint32_t>(kActionCodeFromAngle, side(), load<uint32_t>(profile + kProfileAngleB)));
    const uint8_t classA =
        static_cast<uint8_t>(call_game<uint32_t>(kClassifyAction, side(), load<uint32_t>(profile + kProfileAngleA)));
    const uint8_t classB =
        static_cast<uint8_t>(call_game<uint32_t>(kClassifyAction, side(), load<uint32_t>(profile + kProfileAngleB)));

    const uint32_t ballObject = ball();
    const float ballZ = load<float>(ballObject + kBallZ);
    const float ballX = load<float>(ballObject + kBallX);
    const uint32_t slotCode = call_game<uint32_t>(kSlotCodeIsTwo, side(), ballX, ballZ);
    if (slotCode != 0 && load<uint32_t>(ai + kAiSlotGate) != 0) return 0;

    const bool aiOutsideArc = call_game<uint32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kAiAngle),
                                                  load<float>(player + kPlayerPosition), kArcDegrees) == 0;
    const bool profileOutsideArc = call_game<uint32_t>(kAngleInsideArc, team, load<uint32_t>(profile + kProfileAngleB),
                                                       load<float>(player + kPlayerPosition), kArcDegrees) == 0;
    const int32_t teamCode = load<float>(player + kPlayerPosition) > 0.0f ? load<int8_t>(team + kTeamCodePositive)
                                                                          : load<int8_t>(team + kTeamCodeNegative);
    const int32_t farCode = blocked == teamCode ? 5 : 4;

    // The direction patterns, each for one value of the blocked flag.
    const bool pattern1 = (codeA == 2 && codeB == 1 && blocked == 0) || (codeA == 6 && codeB == 7 && blocked == 1);
    const bool pattern2 = (codeA == 7 && codeB == 0 && blocked == 1) || (codeA == 1 && codeB == 0 && blocked == 0);
    const bool pattern3 = classB == 2 && ((blocked == 0 && (codeA == 7 || codeA == 3)) ||
                                          (blocked == 1 && (codeA == 5 || codeA == 1)) || classA == 2);
    const bool pattern4 = (codeA == 0 && codeB == 1 && blocked == 1) || (codeA == 0 && codeB == 7 && blocked == 0);

    int32_t code = 0;
    if (load<uint32_t>(ai + kAiEnabled) != 0) {
        if (pattern1) {
            if (mode != 0 && call_game<uint32_t>(kOutsideWindow, match.world(), side()) == 0 &&
                std::fabs(load<float>(ball() + kBallZ)) > kBallSideLimit && profileOutsideArc) {
                code = 8;
            } else if (mode == 3) {
                code = 7;
            } else if (mode != 0) {
                code = 2;
            }
        } else if (pattern2) {
            if (kBallSideLimit > std::fabs(load<float>(ball() + kBallZ))) {
                if (mode == 2)
                    code = 2;
                else if (mode == 3)
                    code = 7;
            }
        } else if (pattern3) {
            if (slotCode == 0 && aiOutsideArc && std::fabs(load<float>(player + kPlayerPosition)) > kPlayerFarLimit) {
                code = mode == 3 ? 3 : farCode;
            }
        } else if (pattern4) {
            if ((modeB == 2 || modeB == 3) && kPlayerNearLimit > std::fabs(load<float>(player + kPlayerPosition))) {
                code = 7;
            }
        }
    }
    if (code != 0) return code;

    if (classA == classB && (classA == 4 || classA == 1)) return 1;
    if (pattern4 && aiOutsideArc) return 6;
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B072E, ai_pass_state_code, game::player::pass_state_code)
