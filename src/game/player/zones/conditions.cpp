// Zone conditions of the AI: whether the player's current entry code (+199, the code set by player_enter_state) still
// fits where the other player is. The other player's floats at +1136 / +1144 are compared by magnitude, so the tests
// are symmetric about the pitch centre lines. The context (r14) is a ContextPointer; its +4 word is the world record.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Player records.
constexpr uint32_t kDescriptor = 0;          // word: descriptor record; its byte at +17 is a mode
constexpr uint32_t kDescriptorMode = 17;
constexpr uint32_t kEntryCode = 199;         // byte: the entry code
constexpr uint32_t kTableIndex = 140;        // u16: index into the context's +56 table
constexpr uint32_t kAcrossCoord = 1136;      // float of the other player, compared by magnitude ("x")
constexpr uint32_t kAlongCoord = 1144;       // float of the other player, compared by magnitude ("z")
constexpr uint32_t kTeamRecord = 3328;       // word: team record
constexpr uint32_t kTeamHeading = 132;       // s16 of the team record
// Context and world.
constexpr uint32_t kContextWorld = 4;        // context word: world record
constexpr uint32_t kContextTable = 56;       // context word: table of record addresses
constexpr uint32_t kWorldOverride = 14680;   // world byte: non-zero makes some codes always fit
constexpr uint32_t kWorldBall = 14488;       // world word: a record with an s16 at +6 and a float at +20
constexpr uint32_t kBallHeading = 6;
constexpr uint32_t kBallValue = 20;
constexpr uint32_t kIndexedMode = 17;        // byte of the indexed record

constexpr float kLimit37 = 37.5f;
constexpr float kLimit39 = 39.07f;
constexpr float kLimit42 = 42.5f;
constexpr float kLimit43 = 43.57f;
constexpr float kNarrow9 = 0x1.233332p+3f;    // game value 9.09999943
constexpr float kNarrow10 = 0x1.3E6664p+3f;   // game value 9.94999886
constexpr float kNarrow20 = 0x1.419998p+4f;   // game value 20.0999985
constexpr float kBallMinimum = 0x1.BC71C4p+1f;  // game value 3.47222185
constexpr int32_t kHeadingSpread = 28671;

}  // namespace

// Returns 1 when the entry code fits the other player's position, 0 when it does not.
int32_t entry_code_fits_zone(uint32_t player, uint32_t other, ContextPointer context) {
    const uint32_t team = load<uint32_t>(other + kTeamRecord);
    const uint32_t index = load<uint16_t>(player + kTableIndex);
    const uint32_t indexed = load<uint32_t>(load<uint32_t>(context.address + kContextTable) + 4 * index);
    const auto across = [&] { return std::fabs(load<float>(other + kAcrossCoord)); };
    const auto along = [&] { return std::fabs(load<float>(other + kAlongCoord)); };
    const auto code = [&] { return load<uint8_t>(player + kEntryCode); };

    // A special descriptor mode paired with indexed mode 17 uses its own limits for three codes.
    if (load<uint8_t>(load<uint32_t>(player + kDescriptor) + kDescriptorMode) == 1 &&
        load<uint8_t>(indexed + kIndexedMode) == 17) {
        if (code() == 123 && across() > kLimit42 && kNarrow10 > along()) return 1;
        if (code() == 124 && kLimit39 > across()) return 1;
        if (code() != 127) return 0;
        return across() > kLimit39 ? 1 : 0;
    }

    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    switch (code()) {
        case 116:
            if (!(across() > kLimit37)) return 0;
            return kNarrow20 > along() ? 1 : 0;
        case 109:
        case 63:
            if (!(across() > kLimit42)) return 0;
            return kNarrow10 > along() ? 1 : 0;
        case 123:
            return across() > kLimit39 ? 1 : 0;
        case 64:
        case 127:
            if (!(across() > kLimit39)) return 0;
            return kNarrow10 > along() ? 1 : 0;
        case 110:
        case 62:
        case 124: {
            if (load<uint8_t>(world + kWorldOverride) != 0) return 1;
            if (across() > kLimit37) return 0;
            const uint32_t ball = load<uint32_t>(world + kWorldBall);
            if (kBallMinimum > load<float>(ball + kBallValue)) return 0;
            // 16-bit heading difference between the ball record and the team, folded to its magnitude.
            const int32_t delta =
                static_cast<int16_t>(load<int16_t>(ball + kBallHeading) - load<int16_t>(team + kTeamHeading));
            const int32_t spread = static_cast<int32_t>(static_cast<uint32_t>(delta >= 0 ? delta : -delta) & 0xFFFF);
            return spread >= kHeadingSpread ? 1 : 0;
        }
        case 65:
            if (load<uint8_t>(world + kWorldOverride) != 0) return 1;
            if (!(kNarrow9 > along())) return 1;
            return across() > kLimit43 ? 0 : 1;
        default:
            return 1;
    }
}

namespace {

constexpr uint32_t kAnyInCone = 0x0C0E4C8A;  // team_any_in_cone(team, side, value, inner, outer, width)
constexpr float kConeInner = 0.5f, kConeOuter = 3.0f, kConeWidth = 0.5f;

// AI step records: +0 a record with side bytes at +12, +14 and +15; +4 the player; +140 a word compared with the world.
constexpr uint32_t kStepSubject = 0, kStepPlayer = 4, kStepKey = 140;
constexpr uint32_t kSubjectSide = 12, kSubjectSideA = 14, kSubjectSideB = 15;
constexpr uint32_t kPlayerRange = 148, kPlayerRangeLimit = 152;   // floats of the player
constexpr uint32_t kPlayerHeading = 132;                          // s16 of the player
constexpr uint32_t kContextMatch = 8;                             // context word: a record with a side word at +60
constexpr uint32_t kMatchSide = 60;
constexpr int32_t kAnySide = -2;
constexpr uint32_t kWorldKey = 14496, kWorldSide = 14504;         // words of the world record
constexpr float kRangeMinimum = 0x1.740B76p+2f;                   // game value 5.81319952
constexpr int32_t kQuarterTurn = 16383;

}  // namespace

// 1 when no member of the subject's team is in the cone for either of its two side bytes, else 0.
int32_t cone_clear_both_sides(uint32_t step, uint32_t value) {
    GuestFrame frame(20);  // saved r13, two float registers, return address and one local word
    const uint32_t subject = load<uint32_t>(step + kStepSubject);
    if (call_game<int32_t>(kAnyInCone, subject, static_cast<int32_t>(load<int8_t>(subject + kSubjectSideA)), value,
                           kConeInner, kConeOuter, kConeWidth) != 0)
        return 0;
    if (call_game<int32_t>(kAnyInCone, subject, static_cast<int32_t>(load<int8_t>(subject + kSubjectSideB)), value,
                           kConeInner, kConeOuter, kConeWidth) != 0)
        return 0;
    return 1;
}

// Side condition of an AI step: 1 when the subject's side does not match the match side (unless that is "any"), or
// when neither the world's key nor its side matches; otherwise 0 unless the player's range value is at least the
// minimum, exceeds its limit and the player's heading is within a quarter turn of the ball record's.
int32_t step_side_mismatch(uint32_t step, ContextPointer context) {
    const uint32_t subject = load<uint32_t>(step + kStepSubject);
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    const int32_t matchSide = load<int32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchSide);
    if (matchSide != kAnySide && load<int8_t>(subject + kSubjectSide) != matchSide) return 1;
    if (kRangeMinimum > load<float>(player + kPlayerRange)) return 0;

    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    if (load<uint32_t>(world + kWorldKey) != load<uint32_t>(step + kStepKey) &&
        load<int32_t>(world + kWorldSide) != load<int8_t>(subject + kSubjectSide))
        return 1;
    if (!(load<float>(player + kPlayerRange) > load<float>(player + kPlayerRangeLimit))) return 0;

    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const int32_t delta =
        static_cast<int16_t>(load<int16_t>(player + kPlayerHeading) - load<int16_t>(ball + kBallHeading));
    const int32_t spread = static_cast<int32_t>(static_cast<uint32_t>(delta >= 0 ? delta : -delta) & 0xFFFF);
    return spread >= kQuarterTurn ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05C78E, ai_entry_code_fits_zone, game::player::entry_code_fits_zone)
VS2_GAME_FUNCTION(0x0C0A1E4A, ai_cone_clear_both_sides, game::player::cone_clear_both_sides)
VS2_GAME_FUNCTION(0x0C0A1EC0, ai_step_side_mismatch, game::player::step_side_mismatch)
