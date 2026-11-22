// A gate of the ball update (sub_0c0b22e2): whether the current entry of a ball AI record, for a player of a team,
// may go ahead given the ball's position and the heading from the ball to the member of the team's cell 0 (team
// +347 picks it from the team's member list). Field meanings beyond the comparisons are not established.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;     // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kRecordHeading = 224;  // s16
constexpr uint32_t kRecordMode = 173;     // u8: 1 adds the last checks
constexpr uint32_t kEntryCode = 37;       // u8: the ball action code; only 0 and 5 pass

// Player, AI and team records.
constexpr uint32_t kPlayerSide = 14;     // s8: index of the team in the context
constexpr uint32_t kPlayerAi = 3328;     // word: AI record
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kAiActive = 17;       // s8: zero fails the check
constexpr uint32_t kAiHeading = 52;      // word
constexpr uint32_t kAiAimHeading = 660;  // s16
constexpr uint32_t kAiRange = 148;       // float of the cell-0 member's AI record
constexpr uint32_t kTeamCellMember = 347;  // s8: cell 0's index into the member list
constexpr uint32_t kTeamMembers = 4;       // words: player indices
constexpr uint32_t kTeamLineX = 864;       // float
constexpr uint32_t kTeamDirection = 76;    // float: a sign factor for x
constexpr uint32_t kTeamHalfCodeAhead = 60, kTeamHalfCodeBehind = 61;  // s8
constexpr int8_t kHalfCodeRequired = 2;

// Match context and world.
constexpr uint32_t kContextAngle = 0;     // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kWorldBallNow = 14488;  // word: the ball's current sample
constexpr uint32_t kSampleX = 8, kSampleHeight = 12, kSampleZ = 16;

constexpr uint8_t kCodeOpen = 0, kCodeFive = 5;
constexpr float kMinRangeCodeFive = 20.0f, kMaxRange = 40.0f;
constexpr float kMaxBallHeight = 0.5f;
constexpr float kLineTolerance = 10.0f;
constexpr float kNearGoalX = 0x1.208F5Cp+5f;  // game value 36.0699997
constexpr float kWideZ = 0x1.233332p+3f;      // game value 9.09999943
constexpr float kBallMaxZ = 0x1.419998p+4f;   // game value 20.0999985
constexpr float kBallFarX = 0x1.787AE0p+5f;   // game value 47.0599976
constexpr uint32_t kAimLimit = 16383, kRecordLimit = 6143, kAiLimit = 4095;
constexpr uint32_t kHalfTurn = 32768;

// |a - b| of two 16-bit headings, as an unsigned halfword.
uint32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
}

uint32_t ball_sample(ContextPointer context) {
    return load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBallNow);
}

}  // namespace

// ball_entry_heading_allowed: 1 when the entry may go ahead, else 0.
int32_t entry_heading_allowed(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kLocalWorld = 0, kLocalSample = 4;
    const SavedMacl savedMacl;
    GuestFrame frame(36);  // five saved registers, return address, MACL and two locals
    const uint32_t entry = record + kEntrySize * load<uint8_t>(record + kEntryIndex);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * load<int8_t>(player + kPlayerSide));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t cell = load<int8_t>(team + kTeamCellMember);
    const uint32_t memberIndex = load<uint32_t>(team + kTeamMembers + 4 * cell);
    const uint32_t member = load<uint32_t>(context.address + kContextPlayers + 4 * memberIndex);
    const uint32_t memberAi = load<uint32_t>(member + kPlayerAi);

    if (load<int8_t>(ai + kAiActive) == 0) return 0;
    const uint8_t code = load<uint8_t>(entry + kEntryCode);
    if (code != kCodeOpen && code != kCodeFive) return 0;
    if (load<uint8_t>(entry + kEntryCode) == kCodeFive && kMinRangeCodeFive > load<float>(memberAi + kAiRange)) {
        return 0;
    }
    if (load<float>(ball_sample(context) + kSampleHeight) > kMaxBallHeight) return 0;
    if (load<float>(memberAi + kAiRange) > kMaxRange) return 0;
    if (std::fabs(load<float>(player + kPlayerX) - load<float>(team + kTeamLineX)) > kLineTolerance) return 0;
    if (0.0f > std::fabs(load<float>(member + kPlayerX)) - std::fabs(load<float>(player + kPlayerX))) return 0;

    // Heading from the ball to the member.
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[kLocalWorld], world);
    const uint32_t sample = load<uint32_t>(world + kWorldBallNow);
    store<uint32_t>(frame[kLocalSample], sample);
    const float dz = load<float>(member + kPlayerZ) - load<float>(sample + kSampleZ);
    const float dx = load<float>(member + kPlayerX) - load<float>(sample + kSampleX);
    const uint32_t angleFunction = load<uint32_t>(context.address + kContextAngle);
    const uint32_t heading = static_cast<uint16_t>(call_game<int32_t>(angleFunction, dx, dz));

    if (kNearGoalX > std::fabs(load<float>(player + kPlayerX)) || std::fabs(load<float>(player + kPlayerZ)) > kWideZ) {
        if (heading_gap(heading, static_cast<uint32_t>(load<int16_t>(ai + kAiAimHeading))) >= kAimLimit) return 0;
    }
    if (heading_gap(heading, static_cast<uint32_t>(load<int16_t>(record + kRecordHeading))) >= kRecordLimit) return 0;
    if (load<uint8_t>(record + kRecordMode) != 1) return 1;
    if (heading_gap(heading, load<uint32_t>(ai + kAiHeading)) >= kAiLimit) return 0;
    if (!(kBallMaxZ > std::fabs(load<float>(ball_sample(context) + kSampleZ)))) return 1;
    const float farX = load<float>(team + kTeamDirection) * kBallFarX;
    const uint32_t halfCode = load<float>(ball_sample(context) + kSampleX) > farX ? kTeamHalfCodeAhead
                                                                                   : kTeamHalfCodeBehind;
    if (load<int8_t>(team + halfCode) != kHalfCodeRequired) return 1;
    const uint32_t aiHeading = load<uint32_t>(ai + kAiHeading);
    const uint32_t magnitude = (static_cast<int32_t>(aiHeading) >= 0 ? aiHeading : 0u - aiHeading) & 0xFFFF;
    if (magnitude == 0) return 0;
    if (magnitude == kHalfTurn) return 0;
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B3C74, ball_entry_heading_allowed, game::player::entry_heading_allowed)
