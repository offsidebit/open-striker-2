// AI aggression level of a player's team, 0..4: the match record's base level, lowered by one when the team is
// trailing on the possession share, the score and the time that has passed.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerOwnSide = 14;       // signed byte: own team index (its low byte indexes the tables)
constexpr uint32_t kPlayerOtherSide = 15;     // signed byte: opposing team index
constexpr uint32_t kContextMatch = 12;        // in the context (r14): match record
constexpr uint32_t kContextClock = 52;        // in the context: record whose word at +48 is the elapsed time
constexpr uint32_t kContextTeams = 76;        // in the context: team records by team index
constexpr uint32_t kMatchBaseLevel = 13;      // signed byte of the match record
constexpr uint32_t kMatchTeamRows = 36;       // 36-byte rows per team in the match record
constexpr uint32_t kRowStride = 36;
constexpr uint32_t kRowCount = 4;             // u16 of a row: a non-zero count on the opposing row allows a drop
constexpr uint32_t kRowScore = 14;            // byte of a row: goals
constexpr uint32_t kTeamPossession = 912;     // word of a team record: possession count
constexpr uint32_t kTeamMode = 733;           // signed byte of a team record: 3 keeps the level
constexpr uint32_t kClockElapsed = 48;
constexpr uint32_t kPhaseDelays = 0x0C17B620; // words per match phase code: time before the level drops (halved)

constexpr uint32_t kGoalClear = 0x0C0ACD7C;   // goal_is_clear_to_score()
constexpr uint32_t kPhaseCode = 0x0C113164;   // match_phase_stat_code(): current match phase code

}  // namespace

// ai_adjusted_rank_level: see the file comment. The level drops when the elapsed time has passed a threshold (half the phase
// delay plus 120 per possession point above 50% and 600 per goal of lead, at most 3), unless the team is in mode 3,
// and only when the team leads by 2+, leads by 1 with 52%+ possession, or is level with 52%+ possession and a
// non-zero row count. The result is clamped to 0..4.
int32_t adjusted_rank(uint32_t player, ContextPointer context) {
    constexpr int32_t kTopLevel = 4;
    constexpr float kPercent = 100.0f;
    constexpr int32_t kShareFloor = 50, kShareCeiling = 60, kShareStrong = 52;
    constexpr int32_t kTimePerShare = 120, kTimePerGoal = 600, kMaxLead = 3;
    const uint32_t ctx = context.address;

    GuestFrame frame(36);  // three saved registers, the return address, MACL and four local words
    store<uint32_t>(frame[0], player);
    int32_t level = load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchBaseLevel);
    if (call_game<int32_t>(kGoalClear) != 0) return level;
    if (static_cast<int8_t>(level) == kTopLevel) return level;

    const uint32_t other = static_cast<uint8_t>(load<int8_t>(player + kPlayerOtherSide));
    const uint32_t own = static_cast<uint8_t>(load<int8_t>(player + kPlayerOwnSide));
    const float otherCount =
        static_cast<float>(load<int32_t>(load<uint32_t>(ctx + kContextTeams + 4 * other) + kTeamPossession));
    const float ownCount =
        static_cast<float>(load<int32_t>(load<uint32_t>(ctx + kContextTeams + 4 * own) + kTeamPossession));
    const int32_t share = static_cast<int32_t>(op_ftrc(ownCount * kPercent / (otherCount + ownCount + 1.0f)));
    const int32_t clampedShare = share >= kShareFloor ? (share > kShareCeiling ? kShareCeiling : share) : kShareFloor;

    const uint32_t rows = load<uint32_t>(ctx + kContextMatch) + kMatchTeamRows;
    const int32_t lead = static_cast<int32_t>(load<uint8_t>(rows + kRowStride * own + kRowScore)) -
                         static_cast<int32_t>(load<uint8_t>(rows + kRowStride * other + kRowScore));
    const uint32_t phase = call_game<uint32_t>(kPhaseCode) & 0xFF;
    const int32_t delay = load<int32_t>(kPhaseDelays + 4 * phase);
    const int32_t halfDelay = (delay + (0 > delay ? 1 : 0)) >> 1;  // halved, rounding towards zero
    const int32_t cappedLead = lead >= 0 ? (lead > kMaxLead ? kMaxLead : lead) : 0;
    const int32_t threshold = static_cast<int32_t>(static_cast<uint32_t>(halfDelay) +
                                                   static_cast<uint32_t>(kTimePerShare * (clampedShare - kShareFloor)) +
                                                   static_cast<uint32_t>(kTimePerGoal * cappedLead));

    const int32_t elapsed = load<int32_t>(load<uint32_t>(ctx + kContextClock) + kClockElapsed);
    if (!(elapsed >= threshold) && load<int8_t>(load<uint32_t>(ctx + kContextTeams + 4 * own) + kTeamMode) != 3) {
        bool drop;
        if (lead >= 2) {
            drop = true;
        } else if (lead == 1 && share >= kShareStrong) {
            drop = true;
        } else if (lead != 0 || !(share >= kShareStrong)) {
            drop = false;
        } else {
            const uint32_t otherRow = load<uint32_t>(ctx + kContextMatch) + kMatchTeamRows + kRowStride * other;
            drop = static_cast<int32_t>(load<uint16_t>(otherRow + kRowCount)) > 0;
        }
        if (drop) level -= 1;
    }
    const int32_t value = static_cast<int8_t>(level);
    if (value < 0) return 0;
    if (value > kTopLevel) return kTopLevel;
    return value;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07C678, ai_adjusted_rank_level, game::player::adjusted_rank)
