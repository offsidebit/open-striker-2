// The AI's check whether a player should start the action recorded in an action record (state 5): a randomised
// score is tested against the situation of the player, the record's heading window and whether another team's
// member stands in the way. The context (r14) is a ContextPointer; its fields are named by offset.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomFunction = refs::kRandomAbs;   // rand_float_abs()
constexpr uint32_t kAnyInCone = 0x0C0E4C8A;              // team_any_in_cone(team, side, value, inner, outer, width)

constexpr uint32_t kContextMatch = 4;      // word: match record (byte +14680 disables the check)
constexpr uint32_t kContextControl = 8;    // word: record whose word +60 is the controlled side id
constexpr uint32_t kContextSides = 76;     // words: side records indexed by the player's slot

// Fields of the action record (first parameter).
constexpr uint32_t kActionState = 0;       // byte: set to 5 when the action is accepted
constexpr uint32_t kActionRole = 1;        // byte
constexpr uint32_t kActionHeading = 12;    // word: heading, low 16 bits
constexpr uint32_t kActionWanted = 16;     // word: wanted heading
constexpr uint32_t kActionTarget = 20;     // word: written with the team value when accepted
constexpr uint32_t kActionMode = 32;       // byte: 2 adds 20 to the score, 1 adds 10
constexpr uint32_t kActionSkill = 44;      // s8

// Fields of the player record (second parameter).
constexpr uint32_t kPlayerId = 12;         // s8
constexpr uint32_t kPlayerSlot = 14;       // s8
constexpr uint32_t kPlayerSideIndex = 15;  // s8
constexpr uint32_t kPlayerX = 1136;
constexpr uint32_t kPlayerZ = 1144;

// Fields of the player's team record.
constexpr uint32_t kTeamShortFlag = 178;   // s8
constexpr uint32_t kTeamValue = 244;       // u16
constexpr uint32_t kTeamFlags = 180;       // word; bit 4 accepts at once

constexpr uint32_t kSideLimitX = 72;       // float: scaled by 20 for the position test
constexpr uint32_t kSideLaneA = 60;        // s8
constexpr uint32_t kSideLaneB = 61;        // s8

constexpr uint32_t kMatchDisabled = 14680; // s8

}  // namespace

// ai_check_action_start @0C07CDA4: returns 1 (and sets the action record's state byte to 5 and its +20 word to the team
// value) when the action is accepted, otherwise 0. `record` is the action record, `player` the acting player.
int32_t check_action_start(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr float kRollScale = 50.0f;
    constexpr float kSideScale = 20.0f;
    constexpr float kFarZ = 25.0f;
    constexpr float kNearZLimit = 0x1.e33330p+3f;     // 15.1 (0x41719998)
    constexpr float kEdgeX = 0x1.088f5cp+5f;          // 33.07 (0x420447AE)
    constexpr float kMidZ = 0x1.233332p+3f;           // 9.1 (0x41119999)
    constexpr float kDegreesToAngle = 0x1.6c16c0p+7f; // 65536 / 360
    constexpr float kHalf = 0.5f;
    constexpr int32_t kLaneStop = 3;
    constexpr int32_t kWindow = 20479;
    constexpr int32_t kTightWindow = 4551;
    constexpr int32_t kLooseWindow = 5461;
    constexpr int32_t kBonusStrong = 20, kBonusWeak = 10;
    constexpr int32_t kAnglesNear = 60, kAnglesFar = 40;
    constexpr int32_t kBaseTight = 65, kBaseLoose = 80, kSkillScale = 5;
    constexpr uint8_t kAcceptedState = 5;

    GuestFrame frame(32);  // six saved registers, the return address and one local word
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * slot);
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    const float roll = call_game<float>(kRandomFunction) * kRollScale;
    int32_t score = static_cast<int32_t>(op_ftrc(roll));
    bool accept = false;

    // |angle difference| of the record's wanted heading against its heading, in 16 bits.
    const auto wrapped_difference = [](int32_t from, int32_t to) { return static_cast<int16_t>(to - from); };
    const auto magnitude = [](int32_t value) { return value >= 0 ? value : -value; };

    const int32_t lane = load<float>(player + kPlayerX) > load<float>(side + kSideLimitX) * kSideScale
                             ? load<int8_t>(side + kSideLaneA)
                             : load<int8_t>(side + kSideLaneB);
    bool rejected = lane == kLaneStop || std::fabs(load<float>(player + kPlayerZ)) > kFarZ ||
                    static_cast<uint32_t>(load<int32_t>(load<uint32_t>(context.address + kContextControl) + 60)) !=
                        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerId))) ||
                    load<int8_t>(load<uint32_t>(context.address + kContextMatch) + kMatchDisabled) == 1;
    if (!rejected) {
        const int32_t span = magnitude(wrapped_difference(load<int32_t>(record + kActionHeading),
                                                          load<int32_t>(record + kActionWanted)));
        rejected = static_cast<int32_t>(static_cast<uint16_t>(span)) > kWindow;
    }
    if (rejected) return 0;

    const uint8_t mode = load<uint8_t>(record + kActionMode);
    if (mode == 2) {
        score += kBonusStrong;
    } else if (mode == 1) {
        score += kBonusWeak;
    }
    const uint32_t team_value = load<uint16_t>(team + kTeamValue);
    const int32_t offset =
        static_cast<int16_t>(load<int32_t>(record + kActionWanted) - static_cast<int32_t>(team_value));
    const auto skill_threshold = [&](int32_t base) {
        const int32_t sum =
            static_cast<int32_t>(load<uint8_t>(record + kActionRole)) + load<int8_t>(record + kActionSkill);
        return base - sum * kSkillScale;
    };
    const auto in_cone = [&](float outer) {
        const uint32_t side_index =
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSideIndex)));
        return call_game<int32_t>(kAnyInCone, player, side_index, team_value, 0.0f, outer, kHalf);
    };
    const auto controls_side = [&]() {
        return static_cast<uint32_t>(load<int32_t>(load<uint32_t>(context.address + kContextControl) + 60)) ==
               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerId)));
    };

    if ((load<uint32_t>(team + kTeamFlags) & 4) != 0) {
        accept = true;
    } else if (kNearZLimit > std::fabs(load<float>(player + kPlayerZ)) &&
               std::fabs(load<float>(player + kPlayerX)) > kEdgeX) {
        const int32_t degrees = kMidZ > std::fabs(load<float>(player + kPlayerZ)) ? kAnglesNear : kAnglesFar;
        const int32_t limit = static_cast<int32_t>(op_ftrc(static_cast<float>(degrees) * kDegreesToAngle));
        accept = !(magnitude(offset) >= limit);
    } else if (load<int8_t>(team + kTeamShortFlag) == 0) {
        if (controls_side() && magnitude(offset) < kTightWindow &&
            static_cast<int32_t>(score & 0xFF) > skill_threshold(kBaseTight)) {
            accept = in_cone(2.0f) == 0;
        }
    } else if (load<int8_t>(team + kTeamShortFlag) == 1 && controls_side() && magnitude(offset) < kLooseWindow &&
               static_cast<int32_t>(score & 0xFF) > skill_threshold(kBaseLoose)) {
        accept = in_cone(3.0f) == 0;
    }

    if (!accept) return 0;
    store<uint8_t>(record + kActionState, kAcceptedState);
    store<uint32_t>(record + kActionTarget, team_value);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07CDA4, ai_check_action_start, game::player::check_action_start)
