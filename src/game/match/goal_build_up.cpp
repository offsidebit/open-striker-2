// The build-up part of the goal-of-the-day score: starting from the base points, the scorer's and the assistant's
// event classes, the field zones the ball crossed between their touches, the attack's passes and runs, the shot's
// distance and the scorer's finish add bonuses; the result is points * (sum of the bonus terms) / 100.
//
// The goal record (r4 of the callers) holds from +24 one 12-byte entry per ball event: s16 replay frame at +0, s8
// team-slot byte at +2 (divided by 11: the team), s16 object index at +4. Event classes are single bits (1, 2, 4,
// 8, 16; 1 marks a class the bonuses skip).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kClassifyEvent = 0x0C0D98C8;      // goal_classify_event(goal, event, shot) -> class bit
constexpr uint32_t kShotDistance = 0x0C0D8BB0;       // goal_shot_distance(goal, shot) -> float
constexpr uint32_t kFeedsScorers = 0x0C0D9D1A;       // goal_event_feeds_scorers(goal, event)
constexpr uint32_t kClass4AfterKind6 = 0x0C0DA1E0;   // goal_event_class4_after_kind6(goal, shot)
constexpr uint32_t kScoreRuns = 0x0C0D9E56;          // goal_score_runs(goal, factor)
constexpr uint32_t kSumSeries = 0x0C0DA2FA;          // math_sum_series(count, step)
constexpr uint32_t kRunPoints = 0x0C0D9EE8;          // goal_score_run_points(goal, from, to, factor)
constexpr uint32_t kCountPasses = 0x0C0D9D9E;        // goal_count_pass_events(goal)
constexpr uint32_t kReadKind1Record = 0x0C0D09F8;    // replay_read_kind1_record(frame, 0): ball position -> 0C29DD28
constexpr uint32_t kClassifyPoint = 0x0C100564;      // player_classify_point(record, x, z) -> zone bit
constexpr uint32_t kStaysLow = 0x0C0DA0BE;           // goal_event_stays_low(goal, event)
constexpr uint32_t kAttackStart = 0x0C0D9704;        // goal_attack_start(goal) -> first event of the attack
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;    // replay_read_player_frame(frame, 0)
constexpr uint32_t kScorerEventLate = 0x0C0D97C2;    // goal_first_scorer_event_late(goal)
constexpr uint32_t kEventScores = 0x0C0D9BA0;        // goal_event_scores(goal, event)

constexpr uint32_t kGoalType = 0x0C2E48BC;           // u32 goal_type
constexpr uint32_t kBallX = 0x0C29DD28, kBallZ = 0x0C29DD30;   // floats written by replay_read_kind1_record

// Goal record.
constexpr uint32_t kScoringSideField = 10, kScoringSideBits = 1026;   // bit field: the scoring team's side
constexpr uint32_t kEventCount = 10;                 // s8, low five bits: number of events
constexpr uint32_t kEvents = 24, kEventSize = 12;
constexpr uint32_t kEventFrame = 0, kEventTeamSlot = 2, kEventObject = 4;
constexpr int32_t kPlayersPerTeam = 11;

// Match controller.
constexpr uint32_t kTeamSides = 76;                  // pointers to the two team side records
constexpr uint32_t kObjectTable = 56;                // pointer to the object pointer table
constexpr uint32_t kSideHeading = 92;                // team side record: s16 attacking heading
constexpr uint32_t kObjectState = 16;                // object: u8 state (7, 14, 16: kept at full score)
constexpr uint32_t kObjectActive = 24;               // object: u8
constexpr uint32_t kObjectAction = 100;              // object: u32 action code

constexpr int32_t kNone = -2;
constexpr uint32_t kTypesWithClassBonus[] = {10, 5, 6, 3, 9, 7, 8, 11, 12};
constexpr uint32_t kShotOnTarget = 6;                // goal type that turns zone bonuses into a 20% cut
constexpr float kRunFactor = 2.5f;
constexpr float kOneAndHalf = 1.5f;

int32_t class_points(uint8_t eventClass, int32_t points, int32_t step2, int32_t step4, int32_t step8, int32_t step16) {
    switch (eventClass) {
        case 2: return points + step2;
        case 4: return points + step4;
        case 8: return points + step8;
        case 16: return points + step16;
        default: return (points / 4) * 3;
    }
}

// The bonus doubled, raised by a half or by a quarter for the event classes 2, 4 and 8.
int32_t class_raise(uint8_t eventClass, int32_t bonus) {
    switch (eventClass) {
        case 2: return bonus + bonus;
        case 4: return bonus + bonus / 2;
        case 8: return bonus + bonus / 4;
        default: return bonus;
    }
}

// `call()` limited to 0..maximum the way the original's macro does it: called again for each test.
template <typename Call>
int32_t clamp_by_calls(Call call, int32_t maximum) {
    if (call() < 0) return 0;
    if (!(maximum >= call())) return maximum;
    return call();
}

}  // namespace

// goal_score_build_up @0C0D8D58: `shot` (the fifth argument, on the stack) is the shot's event, `scorer` and
// `assist` the scorer's and assistant's events (-2: none). The original's frame (six registers, fr12..fr15, pr,
// MACL, 68 bytes) is kept; fr12..fr15 and MACL are restored on exit as it does.
int32_t goal_score_build_up(uint32_t goal, int32_t points, int32_t assist, int32_t scorer, ContextPointer context) {
    const int32_t shot = stack_argument<int32_t>(0);
    SavedMacl savedMacl;
    SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(116);
    if (scorer == kNone) return 0;

    const auto event = [goal](int32_t index) { return goal + kEvents + kEventSize * static_cast<uint32_t>(index); };
    const auto classify = [goal](int32_t index, int32_t of) {
        return static_cast<uint8_t>(call_game<uint32_t>(kClassifyEvent, goal, index, of));
    };
    const auto is_one = [goal](uint32_t function, int32_t index) {
        return call_game<int32_t>(function, goal, index) == 1;
    };
    const auto stays_low = [goal](int32_t index) { return call_game<int32_t>(kStaysLow, goal, index); };
    const auto read_ball = [](int32_t frameNumber) { call_game(kReadKind1Record, frameNumber, 0); };
    const auto object = [&context](int32_t index) {
        return load<uint32_t>(load<uint32_t>(context.address + kObjectTable) + 4 * static_cast<uint32_t>(index));
    };
    const auto twenty_percent_off = [](int32_t value) {
        return game_div(static_cast<int32_t>(static_cast<uint32_t>(value) * 80), 100);
    };

    const uint32_t shotEvent = event(shot), scorerEvent = event(scorer);
    const uint32_t scoringSide = bitfield_extract_s16(goal + kScoringSideField, kScoringSideBits);
    const uint32_t side = load<uint32_t>(context.address + kTeamSides + 4 * scoringSide);
    const auto ball_zone = [side] {
        return call_game<int32_t>(kClassifyPoint, side, load<float>(kBallX), load<float>(kBallZ));
    };
    const uint8_t scorerClass = classify(scorer, shot);
    const uint8_t shotClass = classify(shot, shot);
    const float distance = call_game<float>(kShotDistance, goal, shot);

    int32_t assistRuns = 0, assistZoneBonus = 0, scorerZoneBonus = 0, assistShotBonus = 0;
    int32_t finishBonus = 0, headingBonus = 0, distanceBonus = 0;

    // Event classes of the assistant, the scorer and the shot, for the goal types that count them.
    const uint32_t goalType = load<uint32_t>(kGoalType);
    bool countsClasses = false;
    for (const uint32_t type : kTypesWithClassBonus) countsClasses = countsClasses || goalType == type;
    if (countsClasses) {
        if (assist != kNone && is_one(kFeedsScorers, assist)) {
            points = class_points(classify(assist, shot), points, 10, 8, 6, 4);
        }
        if (is_one(kFeedsScorers, scorer)) points = class_points(scorerClass, points, 10, 8, 6, 4);
        if (is_one(kClass4AfterKind6, shot))
            points += 20;
        else
            points = class_points(shotClass, points, 20, 15, 10, 5);
    }

    // Runs of the attack and of the two scorers, as series sums.
    const int32_t runs = call_game<int32_t>(
        kSumSeries, clamp_by_calls([goal] { return call_game<int32_t>(kScoreRuns, goal, kRunFactor); }, 8), 1);
    const auto run_series = [goal](int32_t from) {
        const auto runPoints = [goal, from] {
            return call_game<int32_t>(kRunPoints, goal, from, from + 1, kRunFactor);
        };
        return call_game<int32_t>(kSumSeries, clamp_by_calls(runPoints, 3), 2);
    };
    if (assist != kNone) assistRuns = run_series(assist);
    const int32_t scorerRuns = run_series(scorer) + assistRuns;
    const int32_t passes =
        call_game<int32_t>(kSumSeries, clamp_by_calls([goal] { return call_game<int32_t>(kCountPasses, goal); }, 5), 5);

    // Zones the ball crossed from the assistant's touch to the scorer's.
    if (assist != kNone && is_one(kFeedsScorers, assist)) {
        read_ball(load<int16_t>(event(assist) + kEventFrame));
        const int32_t from = ball_zone();
        read_ball(load<int16_t>(scorerEvent + kEventFrame) - ((scorerClass & 0x0E) == 0 ? 1 : 0));
        const int32_t to = ball_zone();
        if (to & 16) {
            switch (from) {
                case 8: assistZoneBonus = 5; break;
                case 2: assistZoneBonus = 10; break;
                case 16: assistZoneBonus = 15; break;
                case 1: assistZoneBonus = stays_low(assist) == 1 ? 20 : 30; break;
                default: break;
            }
        } else if ((from & 2) && (to & 12)) {
            if (from == 2)
                assistZoneBonus = 10;
            else if (from == 1)
                assistZoneBonus = stays_low(assist) == 1 ? 20 : 10;
        } else {
            const uint32_t type = load<uint32_t>(kGoalType);
            if ((from & 16) && (to & 3)) {
                if (type == kShotOnTarget)
                    points = twenty_percent_off(points);
                else
                    assistZoneBonus = 15;
            } else if ((from & 12) && (to & 2)) {
                if (type == kShotOnTarget)
                    points = twenty_percent_off(points);
                else
                    assistZoneBonus = 10;
            }
        }
        assistZoneBonus = class_raise(scorerClass, assistZoneBonus);
    }

    // Zones from the scorer's touch to the shot.
    if (is_one(kFeedsScorers, scorer)) {
        read_ball(load<int16_t>(scorerEvent + kEventFrame));
        const int32_t from = ball_zone();
        read_ball(load<int16_t>(shotEvent + kEventFrame) - ((shotClass & 0x0E) == 0 ? 1 : 0));
        const int32_t to = ball_zone();
        if ((to & 12) && (stays_low(scorer) == 1 || (from & 12) == 0)) {
            switch (from) {
                case 8: scorerZoneBonus = 5; break;
                case 4: scorerZoneBonus = 10; break;
                case 1: scorerZoneBonus = 15; break;
                case 2:
                    if (assistZoneBonus == 0) scorerZoneBonus = stays_low(scorer) == 1 ? 15 : 30;
                    break;
                default: break;
            }
            if (shotClass & 0x0E) {
                if (stays_low(scorer) == 1) scorerZoneBonus += scorerZoneBonus / 2;
                scorerZoneBonus = class_raise(shotClass, scorerZoneBonus);
            }
        }
    }
    const int32_t zoneBonus = assistZoneBonus + scorerZoneBonus;

    // Every touch of the attack by the scoring team up to the scorer's: a weight by its class (whether the player
    // was in action 12 or 16, or the ball stayed low), halved when neither it nor the touch before stayed low; the
    // weights add up to the finish sum, and a growing amount (10 for the two scorers, 5 for the others) times the
    // second weight to the points.
    float finish = 0.0f, weight = 0.0f, share = 0.0f, amount = 0.0f;
    const int32_t start = call_game<int32_t>(kAttackStart, goal);
    for (int32_t index = start; index <= scorer; ++index) {
        const uint32_t touch = event(index);
        const uint8_t touchClass = classify(index, shot);
        if (!is_one(kFeedsScorers, index)) continue;
        if (static_cast<uint32_t>(game_div(load<int8_t>(touch + kEventTeamSlot), kPlayersPerTeam)) !=
            bitfield_extract_s16(goal + kScoringSideField, kScoringSideBits)) {
            continue;
        }
        if (touchClass & 1) continue;
        share = 0.0f;
        call_game(kReadPlayerFrame, load<int16_t>(touch + kEventFrame), 0);
        const uint32_t player = object(load<int16_t>(touch + kEventObject));
        if (load<uint8_t>(player + kObjectActive) == 1 &&
            (load<uint32_t>(player + kObjectAction) == 16 || load<uint32_t>(player + kObjectAction) == 12)) {
            switch (touchClass) {
                case 2: weight = 3.0f, share = 1.0f; break;
                case 4: weight = 2.5f, share = 0x1.999998p-1f; break;    // 0.8 (0x3F4CCCCC)
                case 8: weight = 2.0f, share = 0x1.333332p-1f; break;    // 0.6 (0x3F199999)
                case 16: weight = kOneAndHalf, share = 0x1.999998p-2f; break;    // 0.4 (0x3ECCCCCC)
                default: break;
            }
        } else if (touchClass & 2) {
            if (stays_low(index) == 1) {
                weight = 3.0f, share = kOneAndHalf;
                if (index == scorer && assist != kNone) {
                    switch (shotClass) {
                        case 2: assistShotBonus = 30; break;
                        case 4: assistShotBonus = 25; break;
                        case 8: assistShotBonus = 20; break;
                        default: break;
                    }
                }
            } else {
                weight = 1.0f, share = 0x1.999998p-2f;    // 0.4
            }
        }
        if (share == 0.0f) continue;
        if (index != start && stays_low(index - 1) == 0 && stays_low(index) == 0) {
            weight = weight * 0.5f;
            share = share * 0.5f;
        }
        finish = finish + weight;
        if (index == scorer) finish = (finish + -1.0f) * kOneAndHalf;
        amount = amount + ((index == assist || index == scorer) ? 10.0f : 5.0f);
        points += static_cast<int32_t>(op_ftrc(amount * share));
    }

    // The shot itself.
    call_game(kReadPlayerFrame, load<int16_t>(shotEvent + kEventFrame), 0);
    const uint32_t shooter = object(load<int16_t>(shotEvent + kEventObject));
    if (load<uint8_t>(shooter + kObjectState) == 7 && (shotClass & 0x0E)) {
        switch (shotClass) {
            case 2: distanceBonus = static_cast<int32_t>(op_ftrc(distance * 2.0f)); break;
            case 4: distanceBonus = static_cast<int32_t>(op_ftrc(distance * kOneAndHalf)); break;
            case 8: distanceBonus = static_cast<int32_t>(op_ftrc(distance * 1.0f)); break;
            default: break;
        }
        if (call_game<int32_t>(kScorerEventLate, goal) == 0) {
            points += 10;
            if (stays_low(scorer) == 1) {
                switch (scorerClass) {
                    case 2: finish = finish + 5.0f; break;
                    case 4: finish = finish + 4.0f; break;
                    case 8: finish = finish + 3.0f; break;
                    case 16: finish = finish + 2.0f; break;
                    default: break;
                }
            } else {
                switch (scorerClass) {
                    case 2: finish = finish + 3.0f; break;
                    case 4: finish = finish + 2.5f; break;
                    case 8: finish = finish + 2.0f; break;
                    case 16: finish = finish + kOneAndHalf; break;
                    default: break;
                }
            }
            // A low finish towards the attacking heading: the direction from the scorer's touch to the next event
            // within about 80 degrees (14563 of 65536) of the side's heading.
            if (stays_low(scorer) == 1 && is_one(kEventScores, scorer)) {
                constexpr int32_t kHeadingWindow = 14563;
                read_ball(load<int16_t>(scorerEvent + kEventSize + kEventFrame));
                const float nextX = load<float>(kBallX), nextZ = load<float>(kBallZ);
                read_ball(load<int16_t>(scorerEvent + kEventFrame));
                const float dz = nextZ - load<float>(kBallZ);
                const float dx = nextX - load<float>(kBallX);
                const auto heading =
                    static_cast<uint16_t>(static_cast<int16_t>(context_angle(context.address, dx, dz)));
                const auto difference = static_cast<int16_t>(load<int16_t>(side + kSideHeading) - heading);
                const int32_t magnitude = difference < 0 ? -difference : difference;
                if (static_cast<uint16_t>(magnitude) < kHeadingWindow) {
                    if (shotClass == 2)
                        headingBonus = 30;
                    else if (shotClass == 4)
                        headingBonus = 15;
                }
            }
        }
    }
    if (!(1.0f > finish)) {
        const int32_t whole = static_cast<int32_t>(op_ftrc(finish));
        finishBonus = call_game<int32_t>(kSumSeries, 1 > whole ? 1 : (12 >= whole ? whole : 12), 1);
    }

    if (shotClass & 1) points /= 2;
    const uint8_t shooterState = load<uint8_t>(shooter + kObjectState);
    if (shooterState != 7 && shooterState != 14 && shooterState != 16) points /= 2;
    // A goal whose last event belongs to another team than the shot's, or whose first scoring event came late,
    // loses 20%.
    const int32_t last = (load<int8_t>(goal + kEventCount) & 0x1F) - 1;
    if (load<int8_t>(event(last) + kEventTeamSlot) != load<int8_t>(shotEvent + kEventTeamSlot) ||
        call_game<int32_t>(kScorerEventLate, goal) == 1) {
        points = twenty_percent_off(points);
    }
    const uint32_t total = static_cast<uint32_t>(assistShotBonus + zoneBonus + runs + scorerRuns + passes +
                                                 finishBonus + headingBonus + distanceBonus);
    return static_cast<int16_t>(game_div(static_cast<int32_t>(multiply_32(total, static_cast<uint32_t>(points))), 100));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D8D58, goal_score_build_up, game::match::goal_score_build_up)
