// Ratings of a side computed from the team statistics table (0C2E65BC: a row of 80 bytes per level, a 40-byte
// entry per side): one row's rating, and the HUD level meter's rating over the rows up to a level. Which match
// figure each entry byte counts is not established; the fields are named by offset.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kTeamStats = 0x0C2E65BC, kRowBytes = 80, kSideBytes = 40;
constexpr int32_t kLastRow = 4;

uint32_t stat_row(int32_t row) { return kTeamStats + kRowBytes * static_cast<uint32_t>(row); }

int32_t clamp_row(int32_t row) { return row < 0 ? 0 : row > kLastRow ? kLastRow : row; }

// value / 2 rounded toward zero (the original's cmp/gt, addc, shar).
int32_t half_toward_zero(int32_t value) { return (value + (0 > value ? 1 : 0)) >> 1; }

// The compiler's clamp of `value` to [low, high], both orders of the bounds handled as it does.
int32_t clamp_between(int32_t value, int32_t low, int32_t high) {
    if (high >= low) {
        if (!(value >= low)) return low;
        if (!(high >= value)) return high;
        return value;
    }
    if (high > value) return high;
    if (value > low) return low;
    return value;
}

// A team-statistics average mapped to a score: 0 around 50, half the distance beyond 49..51 otherwise, clamped.
int32_t average_score(int32_t average) {
    constexpr int32_t kAbove = 51, kCentre = 49;
    int32_t score;
    if (average >= kAbove) {
        score = half_toward_zero(average - kCentre);
    } else if (average > kCentre) {
        score = 0;
    } else {
        score = half_toward_zero(average - kAbove);
    }
    return clamp_between(score, -5, 5);
}

}  // namespace

// hud_team_row_rating: rates `side` in row `row` (clamped to 0..4) of the team statistics table by five terms:
//   * the byte +0 of both sides compared: -1 when equal; with the side's byte +11 at 2, 0 when ahead and -1
//     behind; otherwise the row clamped to 0..2 when ahead, or row - 4 clamped to -4..-2 when behind;
//   * the side's byte +5 and byte +8 as scores around 50 (a quarter of the distance beyond 48..52), the first
//     clamped to -3..3, the second to +-(byte +6 / (halfword +12 / 8) + 1);
//   * from the other side's byte +4 (n): 1 for 0, 0 for 1, else 1 - n; clamped to -3..1;
//   * the side's word +16 per other side's byte +0 plus one (q): q / 100 from 100, -1 below, -2 for 0.
int32_t row_rating(int32_t row, uint32_t side) {
    constexpr uint32_t kOwnCount = 0, kOwnKind = 11, kOwnScoreA = 5, kOwnScoreB = 8;
    constexpr uint32_t kOwnSpread = 6, kOwnSpreadDivisor = 12, kOwnTotal = 16;
    constexpr uint32_t kOtherCount = 4, kOtherBase = 0;
    constexpr uint8_t kKindTwo = 2;
    constexpr int32_t kQuarter = 4, kHundred = 100;

    const int32_t clampedRow = clamp_row(row);
    const uint32_t entry = stat_row(clampedRow);
    const uint32_t own = entry + kSideBytes * (side & 0xFF);
    const uint32_t other = entry + kSideBytes * ((1 - side) & 0xFF);

    int32_t lead;
    const uint32_t ownCount = load<uint8_t>(own + kOwnCount), otherCount = load<uint8_t>(other + kOwnCount);
    if (ownCount == otherCount) {
        lead = -1;
    } else if (load<uint8_t>(own + kOwnKind) == kKindTwo) {
        lead = ownCount > otherCount ? 0 : -1;
    } else if (static_cast<int32_t>(ownCount) > static_cast<int32_t>(otherCount)) {
        lead = clamp_between(clampedRow, 0, 2);
    } else {
        const int32_t behind = clampedRow - 4;
        lead = behind < -4 ? -4 : behind > -2 ? -2 : behind;
    }

    const auto quarter_score = [](int32_t value) {
        constexpr int32_t kAbove = 52, kBelow = 48;
        if (value >= kAbove) return game_div(value - kBelow, kQuarter);
        if (value > kBelow) return 0;
        return game_div(value - kAbove, kQuarter);
    };
    const int32_t scoreA = clamp_between(quarter_score(load<uint8_t>(own + kOwnScoreA)), -3, 3);
    const int32_t rawB = quarter_score(load<uint8_t>(own + kOwnScoreB));
    // The halfword is zero-extended, so the compiler's rounding of the signed /8 never applies.
    const int32_t spreadDivisor = static_cast<int32_t>(load<uint16_t>(own + kOwnSpreadDivisor)) >> 3;
    // Wrapping like the original's add and neg (a zero divisor gives the largest quotient).
    const uint32_t bound = static_cast<uint32_t>(game_div(load<uint8_t>(own + kOwnSpread), spreadDivisor)) + 1;
    const int32_t scoreB = clamp_between(rawB, static_cast<int32_t>(0u - bound), static_cast<int32_t>(bound));

    const int32_t otherFour = load<uint8_t>(other + kOtherCount);
    const int32_t countTerm = otherFour == 0 ? 1 : otherFour == 1 ? 0 : 1 - otherFour;
    const int32_t scoreC = clamp_between(countTerm, -3, 1);

    const int32_t perBase = game_div(load<int32_t>(own + kOwnTotal), load<uint8_t>(other + kOtherBase) + 1);
    const int32_t scoreD = perBase >= kHundred ? game_div(perBase, kHundred) : perBase != 0 ? -1 : -2;
    return scoreA + lead + scoreB + scoreC + scoreD;
}

// hud_compute_meter_level: rates `side` over the rows 0..`level` (clamped to 0..4) for the HUD level meter
// (0C2E6750, level_meter.cpp). Four terms are summed into the meter's +10 byte:
//   * the side's average of byte +5 and of byte +8, each as a score of -5..5 around 50 (half the distance beyond
//     49..51);
//   * from the other side's byte +4 summed over the rows (n): the row count for 0, half of it for 1, 0 for 2,
//     otherwise -(n * n / rows); clamped to -8..5;
//   * a fifth of the side's word +16 summed over the rows, weighted by (80 - 10 (m - 1)) / 100 for the other side's
//     summed byte +0 (m; weight 1 when it is 0), then (x - 25) / 5 below 25 and x / 25 from there.
// Half the side's summed byte +9 (a signed byte, unlike the others) goes to the meter's +9 byte; the two bytes'
// sum is the level.
int32_t compute_level(int32_t level, int32_t side) {
    constexpr uint32_t kOwnAverageA = 5, kOwnAverageB = 8, kOwnTotal = 16, kOwnHalved = 9;
    constexpr uint32_t kOtherCount = 4, kOtherWeight = 0;
    constexpr int32_t kTotalDivisor = 5;
    constexpr float kWeightBase = 80.0f, kWeightScale = 100.0f;
    constexpr int32_t kWeightStep = 10;
    constexpr float kPivot = 25.0f, kBelowPivot = -25.0f, kBelowScale = 5.0f;
    constexpr uint32_t kMeterRecord = 0x0C2E6750;
    constexpr uint32_t kTermA = 9, kTermB = 10;     // meter record: s8

    const int32_t last = clamp_row(level);
    const uint32_t own = kSideBytes * static_cast<uint32_t>(side);
    const uint32_t other = kSideBytes * (static_cast<uint32_t>(1 - side) & 0xFF);
    int32_t sumA = 0, sumB = 0, sumHalved = 0, otherCount = 0, otherWeight = 0;
    uint32_t total = 0;
    if (last >= 0) {
        for (int32_t row = 0; row <= last; ++row) {
            const uint32_t entry = stat_row(row);
            sumA += load<uint8_t>(entry + own + kOwnAverageA);
            total += load<uint32_t>(entry + own + kOwnTotal);
            sumB += load<uint8_t>(entry + own + kOwnAverageB);
            sumHalved += load<int8_t>(entry + own + kOwnHalved);    // the one byte read signed
            otherCount += load<uint8_t>(entry + other + kOtherCount);
            otherWeight += load<uint8_t>(entry + other + kOtherWeight);
        }
    }
    const int32_t rows = last + 1;
    const int32_t scoreA = average_score(game_div(sumA, rows));
    const int32_t scoreB = average_score(game_div(sumB, rows));
    const float scaledTotal = static_cast<float>(game_div(static_cast<int32_t>(total), kTotalDivisor));

    int32_t countTerm;
    if (otherCount == 0) {
        countTerm = rows;
    } else if (otherCount == 1) {
        countTerm = half_toward_zero(rows);
    } else if (otherCount == 2) {
        countTerm = 0;
    } else {
        const uint32_t square = static_cast<uint32_t>(otherCount) * static_cast<uint32_t>(otherCount);
        countTerm = -game_div(static_cast<int32_t>(square), rows);
    }
    const int32_t scoreC = clamp_between(countTerm, -8, 5);

    float weight = 1.0f;
    if (otherWeight != 0) {
        weight = (kWeightBase - static_cast<float>((otherWeight - 1) * kWeightStep)) / kWeightScale;
    }
    const float weighted = scaledTotal * weight;
    const int32_t scoreD = static_cast<int32_t>(kPivot > weighted ? op_ftrc((weighted + kBelowPivot) / kBelowScale)
                                                                   : op_ftrc(weighted / kPivot));

    // The second score is read back as the low byte of its stack word.
    const int32_t sum = static_cast<int8_t>(scoreB) + scoreA + scoreC + scoreD;
    store<int8_t>(kMeterRecord + kTermB, static_cast<int8_t>(sum));
    store<int8_t>(kMeterRecord + kTermA, static_cast<int8_t>(half_toward_zero(sumHalved)));
    return load<int8_t>(kMeterRecord + kTermA) + load<int8_t>(kMeterRecord + kTermB);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CD338, hud_team_row_rating, game::hud::row_rating)
VS2_GAME_FUNCTION(0x0C0CD5DE, hud_compute_meter_level, game::hud::compute_level)
