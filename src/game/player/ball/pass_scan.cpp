// The team-mate scan of a player's ball AI record: the record's distance window (+176 near, +180 far) and value window
// (+188 near, +192 far) are first adjusted to the situation, then every team-mate in reach who faces back towards the
// player is handed to the candidate evaluator (0C0B4704), which keeps the best candidate so far in two frame words.
// What exactly the windows measure is not established; the names follow how the code pairs them.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kDistanceBand = 0x0C1003FC;     // player_distance_band(team, distance) -> 0..3
constexpr uint32_t kIsPassive = 0x0C0B46E4;        // player_action_is_passive(code)
constexpr uint32_t kAngleInsideArc = 0x0C102404;   // player_angle_inside_arc(team, angle, z, arc)
constexpr uint32_t kEvaluate = 0x0C0B4704;         // (ai, player, mate, &bestValue, slope, distance, x, z), &best
constexpr uint32_t kCode13Update = 0x0C0B5750;     // (ai, player)
constexpr uint32_t kSpecialActionUpdate = 0x0C0B599A;  // (ai, player)

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;     // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryDistance = 0;    // float in the entry
constexpr uint32_t kEntryCode = 37;       // byte in the entry: the ball action code
constexpr uint32_t kAction = 136;         // word: pointer to the current action descriptor
constexpr uint32_t kAngle = 148;          // word / s16: the direction of the play
constexpr uint32_t kValueCount = 172;     // u8
constexpr uint32_t kNearDistance = 176, kFarDistance = 180;  // floats
constexpr uint32_t kRadius = 184;         // float: distance of the probe point along kAngle
constexpr uint32_t kNearValue = 188, kFarValue = 192;        // floats
constexpr uint32_t kWideWindow = 232;     // word: 1 = keep the wider value window

constexpr uint32_t kSpecialAction = 0x0C138244;  // the action descriptor with its own update
constexpr uint8_t kCode13 = 13;

// Team record.
constexpr uint32_t kFirstPlayer = 8, kLastPlayer = 44;  // words: player index range
constexpr uint32_t kTeamWord80 = 80;      // word compared as an angle
constexpr uint32_t kTeamAngle84 = 84, kTeamAngle92 = 92;  // s16 angles

// Player record and the AI record a player points to.
constexpr uint32_t kSlot = 12, kTeamIndex = 14;  // s8
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;
constexpr uint32_t kMateHeading = 132;    // s16 in a team-mate's AI record
constexpr uint32_t kMateDistance = 148;   // float in a team-mate's AI record

constexpr uint32_t kEventState = 10;      // byte of the event record (the context word +0x18)

// Magnitude of the 16-bit angle a - b.
uint32_t turn_between(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
}

uint32_t s16_at(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

void scale_field(uint32_t address, float factor) { store<float>(address, load<float>(address) * factor); }

}  // namespace

void ball_pass_scan(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;  // five registers, fr13..fr15, pr, MACL and four local words
    constexpr uint32_t kLocalBest = 0, kLocalBestValue = 4, kLocalX = 8, kLocalZ = 12;
    constexpr float kValueStep = 4.0f;
    const float kMinValue = float_from_bits(0x3C23D70A);       // 0.01
    constexpr float kCloseScale = 1.4f;                       // 0x3FB33333
    const float kPassiveScale = float_from_bits(0x3F999999);  // 1.2, one ulp below 1.2f
    const float kNarrowScale = float_from_bits(0x3ECCCCCC);   // 0.4, one ulp below 0.4f
    constexpr float kNearScale = 0.75f;
    constexpr float kWideZ = 24.0f, kArc = -22.5f, kWideNear = 2.0f;
    const float kReachMargin = float_from_bits(0x3F8CCCCC);   // 1.1, one ulp below 1.1f
    constexpr uint32_t kPassiveTurn = 12287, kAlignedTurn = 4095, kFacingTurn = 10922;
    constexpr uint32_t kHalfTurn = 0x8000;
    constexpr int32_t kNoBest = 32767;
    constexpr float kNoBestValue = 100.0f;

    // The original saves MACL around its own multiply (whose product its callees see) and its calls.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t entry = ai + multiply_u16(kEntrySize, load<uint8_t>(ai + kEntryIndex));
    const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));

    // Every value beyond the first narrows the value window by 4, down to 0.01.
    if (load<uint8_t>(ai + kValueCount) > 1) {
        const float step = static_cast<float>(static_cast<int32_t>(load<uint8_t>(ai + kValueCount) - 1u)) * kValueStep;
        store<float>(ai + kNearValue, load<float>(ai + kNearValue) - step);
        store<float>(ai + kFarValue, load<float>(ai + kFarValue) - step);
        if (kMinValue > load<float>(ai + kNearValue)) store<float>(ai + kNearValue, kMinValue);
        if (kMinValue > load<float>(ai + kFarValue)) store<float>(ai + kFarValue, kMinValue);
    }

    call_game<void>(kPolarOffset, load<uint32_t>(ai + kAngle), frame[kLocalX], frame[kLocalZ],
                    load<float>(player + kPositionX), load<float>(player + kPositionZ), load<float>(ai + kRadius));
    const float pointX = load<float>(frame[kLocalX]);
    const float pointZ = load<float>(frame[kLocalZ]);

    float scale = 0.0f;
    bool scaled = false;
    if (load<int8_t>(context_word(context, kCtxControlRecord) + kEventState) == 0 &&
        call_game<int32_t>(kDistanceBand, team, load<float>(entry + kEntryDistance)) == 3) {
        scale = kCloseScale;
        scaled = true;
    } else if (call_game<int32_t>(kIsPassive, static_cast<uint32_t>(load<uint8_t>(entry + kEntryCode))) == 1 &&
               turn_between(s16_at(ai + kAngle), s16_at(team + kTeamAngle92)) < kPassiveTurn) {
        scale = kPassiveScale;
        scaled = true;
    }

    if (scaled) {
        scale_field(ai + kFarValue, scale);
        scale_field(ai + kNearValue, scale);
        scale_field(ai + kNearDistance, kNearScale);
    } else if (load<int8_t>(entry + kEntryCode) == 0 &&
               !(turn_between(s16_at(ai + kAngle), load<uint32_t>(team + kTeamWord80)) >= kAlignedTurn &&
                 turn_between(s16_at(ai + kAngle), s16_at(team + kTeamAngle84)) >= kAlignedTurn)) {
        const float factor = load<uint32_t>(ai + kWideWindow) == 1 ? kNearScale : kNarrowScale;
        scale_field(ai + kFarValue, factor);
        scale_field(ai + kNearValue, factor);
    } else if (load<uint8_t>(entry + kEntryCode) == kCode13) {
        call_game<void>(kCode13Update, ai, player);
    } else if (load<uint32_t>(ai + kAction) == kSpecialAction) {
        call_game<void>(kSpecialActionUpdate, ai, player);
    }

    // Out wide and inside the team's arc, a close or middle distance band widens the near distance to 2.
    if (load<int8_t>(entry + kEntryCode) == 0 && std::fabs(load<float>(player + kPositionZ)) > kWideZ &&
        call_game<int32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kAngle), load<float>(player + kPositionZ),
                           kArc) != 0) {
        const uint8_t band =
            static_cast<uint8_t>(call_game<int32_t>(kDistanceBand, team, load<float>(entry + kEntryDistance)));
        if (band == 3 || band == 2) store<float>(ai + kNearDistance, kWideNear);
    }

    const float slope = (load<float>(ai + kFarValue) - load<float>(ai + kNearValue)) /
                        (load<float>(ai + kFarDistance) - load<float>(ai + kNearDistance));
    store<float>(frame[kLocalBestValue], kNoBestValue);
    store<int32_t>(frame[kLocalBest], kNoBest);
    for (int32_t index = load<int32_t>(team + kFirstPlayer); index <= load<int32_t>(team + kLastPlayer); ++index) {
        const uint32_t mate = ctx.player(index);
        const uint32_t mateAi = load<uint32_t>(mate + kAiRecord);
        if (load<int8_t>(mate + kSlot) == load<int8_t>(player + kSlot)) continue;
        const float mateDistance = load<float>(mateAi + kMateDistance);
        if (mateDistance > load<float>(ai + kFarDistance) * kReachMargin) continue;
        // The team-mate must face back along the play: his heading within 60 degrees of the reverse direction.
        if (turn_between(s16_at(mateAi + kMateHeading) + kHalfTurn, s16_at(ai + kAngle)) >= kFacingTurn) continue;
        const PushedWords best{frame[kLocalBest]};
        call_game<void>(kEvaluate, ai, player, mate, frame[kLocalBestValue], slope, load<float>(mateAi + kMateDistance),
                        pointX, pointZ);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B436E, ball_pass_scan, game::player::ball_pass_scan)
