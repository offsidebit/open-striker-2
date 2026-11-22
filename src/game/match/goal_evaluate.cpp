// Scoring the goal of the day. The goal record (the last goal's, or in mode 8 the one being replayed) holds from +24
// one 12-byte entry per ball event (s16 replay frame +0, s8 team slot +2 - divided by 11: the team -, s16 kind +4,
// which also indexes the object table at controller +56). From the events this finds the shot (the scoring team's
// last touch before the final event), the scorer and the assistant, classifies the goal into one of twelve types
// (goal_type, see below), computes its points (goal_points, 0..999; most types through goal_score_build_up), adds
// the momentum of the attack, a bonus for the shot's kind and the time the scoring team kept the ball, and finally
// records a new best (with the replay data copied out and a checksum) or counts another try.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReadKind1Record = 0x0C0D09F8;    // replay_read_kind1_record(frame, 0): ball -> 0C29DD28..30
constexpr uint32_t kReadKind3Record = 0x0C0D1696;    // replay_read_kind3_record(frame, 0): players -> 0C29DF48..
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;    // replay_read_player_frame(frame, 0)
constexpr uint32_t kClassifyPoint = 0x0C100564;      // player_classify_point(record, x, z) -> zone bit
constexpr uint32_t kClassifyEvent = 0x0C0D98C8;      // goal_classify_event(goal, event, shot) -> class bit
constexpr uint32_t kShotDistance = 0x0C0D8BB0;       // goal_shot_distance(goal, shot) -> float
constexpr uint32_t kEntryOffset = 0x0C0D8C9C;        // goal_entry_offset(goal) -> float
constexpr uint32_t kAttackStart = 0x0C0D9704;        // goal_attack_start(goal)
constexpr uint32_t kEventScores = 0x0C0D9BA0;        // goal_event_scores(goal, event)
constexpr uint32_t kOtherTeamAfter = 0x0C0D9830;     // goal_other_team_after_scorer(goal)
constexpr uint32_t kFeedsScorers = 0x0C0D9D1A;       // goal_event_feeds_scorers(goal, event)
constexpr uint32_t kClass4AfterKind6 = 0x0C0DA1E0;   // goal_event_class4_after_kind6(goal, shot)
constexpr uint32_t kCountPasses = 0x0C0D9D9E;        // goal_count_pass_events(goal)
constexpr uint32_t kStaysLow = 0x0C0DA0BE;           // goal_event_stays_low(goal, event)
constexpr uint32_t kShotTestA = 0x0C0DA160;          // sub_0c0da160(goal, shot)
constexpr uint32_t kFrameTest = 0x0C0DA06A;          // goal_conceding_keeper_state_high(goal, frame)
constexpr uint32_t kRunStartKind = 0x0C0DA23A;       // goal_run_start_kind_check(goal, event)
constexpr uint32_t kRunPoints = 0x0C0D9EE8;          // goal_score_run_points(goal, from, to, factor)
constexpr uint32_t kSumSeries = 0x0C0DA2FA;          // math_sum_series(count, step)
constexpr uint32_t kBuildUp = 0x0C0D8D58;            // goal_score_build_up(goal, points, assist, scorer, shot)
constexpr uint32_t kClearToScore = 0x0C0ACD7C;       // goal_is_clear_to_score()
constexpr uint32_t kReplayCommand = 0x0C0D1C1A;      // replay_copy_goal_record(6, 0)
constexpr uint32_t kReplayRecordAddress = 0x0C0D1B8C;   // replay_record_address(kind, frame)
constexpr uint32_t kCopyWords = 0x0C0F92A4;          // util_copy_words_shift16(source, offset, count)
constexpr uint32_t kTeamStatAdd = 0x0C0E88A4;        // team_stat_add_10(team, value)

// Results and state.
constexpr uint32_t kGoalType = 0x0C2E48BC;           // u32
constexpr uint32_t kGoalPoints = 0x0C2E4878;         // s32, 0..999
constexpr uint32_t kBest = 0x0C2E486C;               // s16: best goal-of-the-day points
constexpr uint32_t kTries = 0x0C2E486E;              // s16: goals since the best
constexpr uint32_t kShownType = 0x0C2E4874;          // u32: the type shown (13: new best, 14: not counted)
constexpr uint32_t kGoalFlags = 0x0C2E4734;          // u8: 1 new best, 2 types 8/11/12, 4 200+ without a best
constexpr uint32_t kGoalFlags2 = 0x0C2E4735;         // u8: bit 0 set with a new best
constexpr uint32_t kShotDistanceOut = 0x0C2E4894;    // float
constexpr uint32_t kShotOut = 0x0C2E4898, kScorerOut = 0x0C2E489C;
constexpr uint32_t kShotBall = 0x0C2E487C, kLastBall = 0x0C2E4888;   // three floats each
constexpr uint32_t kBonusEnabled = 0x0C2E48A0, kBonusMode = 0x0C2E48AC, kBonusTeam = 0x0C2E48B0;   // u32
constexpr uint32_t kSaveFlags = 0x0C2DB4E4;          // u32: bit 11 set for 300 points or more
constexpr uint32_t kReplayState = 0x0C29EC69;        // u8, set to 2 with a new best
constexpr uint32_t kReplayFrame = 0x0C29E17C;        // u16
constexpr uint32_t kGoalRecordData = 0x0C29E470;     // 120 bytes copied with a new best
constexpr uint32_t kReplayIndex = 0x0C29E15A;        // u8: goal record being replayed (mode 8)
constexpr uint32_t kGoalRecords = 0x0C29E1A0, kGoalRecordSize = 120;
constexpr uint32_t kBallX = 0x0C29DD28, kBallY = 0x0C29DD2C, kBallZ = 0x0C29DD30;
constexpr uint32_t kPlayerX = 0x0C29DF48, kPlayerZ = 0x0C29DFF8;   // floats per player index

// Goal record and events.
constexpr uint32_t kScoringSideField = 10, kScoringSideBits = 1026;
constexpr uint32_t kEventCount = 10;                 // s8, low five bits
constexpr uint32_t kEvents = 24, kEventSize = 12;
constexpr uint32_t kEventFrame = 0, kEventTeamSlot = 2, kEventKind = 4;

// Controller, match state, objects.
constexpr uint32_t kPlayBlock = 8, kMatchRecord = 12, kMatchState = 52, kObjectTable = 56, kTeamSides = 76;
constexpr uint32_t kPlayBlockSide = 176;             // play block: u32 team slot of the side in play
constexpr uint32_t kStateMode = 4;
constexpr uint32_t kObjectState = 16, kObjectState17 = 17, kObjectActive = 24, kObjectEnergy = 27;
constexpr uint32_t kObjectAction = 100;
constexpr uint32_t kSlots = 36, kSlotSize = 36, kSlotActive = 24, kSlotFlags = 28;

constexpr int32_t kNone = -2;
constexpr int32_t kPlayersPerTeam = 11;
constexpr float kTwo = 2.0f;
constexpr float kRunFactor = 2.5f;

// Goal types, by the test that selects them (in this order): 3 and 4 - the first touch's state 13/14 or 17/18 with
// the scoring team alone on the ball; 1 - state 15/16 without a scorer; 2 - state 9/10 with one; 6 and 5 - the
// scorer's state 25/5 with the zones crossed; 9 - shot kinds 175..178; 11, 12 - shot class 2 or the class-4 test
// without a feeding scorer; 8 - a shot from beyond 30; 7 - a shot outside zones 4/8; 10 - any other with a scorer.
constexpr uint32_t kType1 = 1, kType2 = 2, kType3 = 3, kType4 = 4, kType5 = 5, kType6 = 6, kType7 = 7, kType8 = 8;
constexpr uint32_t kType9 = 9, kType10 = 10, kType11 = 11, kType12 = 12;

int32_t truncate(float value) { return static_cast<int32_t>(op_ftrc(value)); }

int32_t twenty_percent_off(int32_t value) {
    return game_div(static_cast<int32_t>(static_cast<uint32_t>(value) * 80), 100);
}

// `call()` limited to 0..maximum the way the original's macro does it: called again for each test.
template <typename Call>
int32_t clamp_by_calls(Call call, int32_t maximum) {
    if (call() < 0) return 0;
    if (!(maximum >= call())) return maximum;
    return call();
}

}  // namespace

// goal_evaluate_score @0C0D7848: the original keeps its frame (six registers, fr12..fr15, pr, MACL and 80 bytes;
// the checksum halfword at +44 is handed to the copy routine) and restores fr12..fr15 and MACL on exit. Every
// call to goal_score_build_up pushes the shot as its fifth argument.
void goal_evaluate_score(ContextPointer context) {
    SavedMacl savedMacl;
    SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(128);
    const uint32_t checksumWord = frame[44];

    store<uint32_t>(kGoalType, 0);
    store<int32_t>(kGoalPoints, 0);
    uint32_t goal = kGoalRecords;
    if (load<int16_t>(load<uint32_t>(context.address + kMatchState) + kStateMode) == 8) {
        goal = multiply_u16(kGoalRecordSize, load<uint8_t>(kReplayIndex)) + kGoalRecords;
    }

    const auto event = [goal](int32_t index) { return goal + kEvents + kEventSize * static_cast<uint32_t>(index); };
    const auto count = [goal] { return (load<int8_t>(goal + kEventCount) & 0x1F); };
    const auto scoring_side = [goal] { return bitfield_extract_s16(goal + kScoringSideField, kScoringSideBits); };
    const auto team_of = [](uint32_t entry) {
        return static_cast<uint32_t>(game_div(load<int8_t>(entry + kEventTeamSlot), kPlayersPerTeam));
    };
    const auto object = [&context](int32_t kind) {
        return load<uint32_t>(load<uint32_t>(context.address + kObjectTable) + 4 * static_cast<uint32_t>(kind));
    };
    const auto read_ball = [](int32_t frameNumber) { call_game(kReadKind1Record, frameNumber, 0); };
    const auto ball_zone = [&context, &scoring_side] {
        const float x = load<float>(kBallX), z = load<float>(kBallZ);
        const uint32_t side = load<uint32_t>(context.address + kTeamSides + 4 * scoring_side());
        return call_game<int32_t>(kClassifyPoint, side, x, z);
    };
    const auto test = [goal](uint32_t function, int32_t argument) {
        return call_game<int32_t>(function, goal, argument);
    };
    const auto passes = [goal] { return call_game<int32_t>(kCountPasses, goal); };
    const auto run_series = [goal](int32_t from) {
        return call_game<int32_t>(kSumSeries, call_game<int32_t>(kRunPoints, goal, from, from + 1, kRunFactor), 5);
    };

    const uint32_t firstEvent = event(0);
    const uint32_t firstToucher = object(load<int16_t>(firstEvent + kEventKind));
    int32_t shot = 0;
    for (int32_t index = count() - 2; index >= 0; --index) {
        if (team_of(event(index)) == scoring_side()) {
            shot = index;
            break;
        }
    }
    const uint32_t shotEvent = event(shot);
    const int16_t shotKind = load<int16_t>(shotEvent + kEventKind);
    read_ball(load<int16_t>(shotEvent + kEventFrame));
    const int32_t shotZone = ball_zone();
    const uint8_t shotClass = static_cast<uint8_t>(call_game<uint32_t>(kClassifyEvent, goal, shot, shot));
    const float distance = call_game<float>(kShotDistance, goal, shot);
    float offset = call_game<float>(kEntryOffset, goal);

    // The scorer: the last earlier touch by another player of the scoring team, if it counts as scoring; the
    // assistant: the touch before it by yet another player, if it scores too.
    int32_t scorer = kNone, assist = kNone;
    for (int32_t index = shot - 1; index >= call_game<int32_t>(kAttackStart, goal); --index) {
        const uint32_t touch = event(index);
        if (load<int8_t>(touch + kEventTeamSlot) == load<int8_t>(shotEvent + kEventTeamSlot)) continue;
        if (team_of(touch) != scoring_side()) continue;
        if (test(kEventScores, index) != 1) break;
        scorer = index;
        const uint32_t scorerEvent = event(index);
        for (int32_t before = index - 1; before >= 0; --before) {
            if (load<int8_t>(event(before) + kEventTeamSlot) == load<int8_t>(scorerEvent + kEventTeamSlot)) continue;
            if (test(kEventScores, before) == 1) assist = before;
            break;
        }
        break;
    }
    uint32_t scorerToucher = 0;
    int32_t scorerZone = 0;
    if (scorer != kNone) {
        const uint32_t scorerEvent = event(scorer);
        scorerToucher = object(load<int16_t>(scorerEvent + kEventKind));
        read_ball(load<int16_t>(scorerEvent + kEventFrame));
        scorerZone = ball_zone();
        call_game(kClassifyEvent, goal, scorer, shot);
    }
    const uint32_t lastEvent = event(count() - 1);
    const uint8_t firstState = load<uint8_t>(firstToucher + kObjectState);
    const uint8_t scorerState = scorer != kNone ? load<uint8_t>(scorerToucher + kObjectState17) : 0;

    // The goal type and its base points.
    const auto set_type = [](uint32_t type) { store<uint32_t>(kGoalType, type); };
    const auto mark_special = [] { store<uint8_t>(kGoalFlags, static_cast<uint8_t>(load<uint8_t>(kGoalFlags) | 2)); };
    const auto first_team_scores = [&] { return team_of(firstEvent) == scoring_side(); };
    const auto no_other_team = [&] { return call_game<int32_t>(kOtherTeamAfter, goal) == 0; };
    const auto scorer_not_feeding = [&] { return scorer == kNone || test(kFeedsScorers, scorer) == 0; };
    int32_t base = 0;
    bool typed = true;
    if (first_team_scores() && no_other_team() && (firstState == 13 || firstState == 14)) {
        set_type(kType3), base = 90;
    } else if (first_team_scores() && no_other_team() && (firstState == 17 || firstState == 18)) {
        set_type(kType4), base = 70;
    } else if (scorer == kNone && no_other_team() && (firstState == 15 || firstState == 16)) {
        set_type(kType1), base = 0;
    } else if (scorer != kNone && no_other_team() && (firstState == 9 || firstState == 10)) {
        set_type(kType2), base = 70;
    } else {
        typed = false;
    }
    if (!typed && scorer != kNone && (scorerState == 25 || scorerState == 5)) {
        if ((scorerZone & 2) && (shotZone & 0x0C)) {
            set_type(kType6), base = 100, typed = true;
        } else if (scorerState == 25 || (scorerState == 5 && (scorerZone & 0x18))) {
            set_type(kType5), base = 80, typed = true;
        }
    }
    if (!typed) {
        if (shotKind == 178 || shotKind == 177 || shotKind == 176 || shotKind == 175) {
            set_type(kType9), base = 100;
        } else if ((shotClass & 2) && scorer_not_feeding()) {
            set_type(kType11), base = 100, mark_special();
        } else if (test(kClass4AfterKind6, shot) == 1 && scorer_not_feeding()) {
            set_type(kType12), base = 100, mark_special();
        } else if (distance > 30.0f) {
            set_type(kType8), base = 100, mark_special();
        } else if (!(distance == 0.0f) && !(shotZone & 0x0C)) {
            set_type(kType7), base = 100;
        } else if (scorer != kNone) {
            set_type(kType10), base = 80;
        }
    }

    // Points by type.
    const auto build_up = [&](int32_t points) {
        PushedWords pushed{static_cast<uint32_t>(shot)};
        return call_game<int32_t>(kBuildUp, goal, points, assist, scorer);
    };
    const auto set_points = [](int32_t points) { store<int32_t>(kGoalPoints, points); };
    bool countsMomentum = true;
    const uint32_t type = load<uint32_t>(kGoalType);
    if (type == kType3) {
        if (scorer == kNone && load<int8_t>(firstEvent + kEventTeamSlot) == load<int8_t>(shotEvent + kEventTeamSlot)) {
            // The first touch was the shot's: the entry offset and the shot distance alone.
            const bool testA = test(kShotTestA, shot) == 1;
            const float divisor = testA ? 32.0f : 10.0f, limit = testA ? 50.0f : 150.0f;
            const int32_t entry = truncate(offset * offset * (testA ? 20.0f : 15.0f));
            float range;
            if (0.0f > distance * distance / divisor)
                range = 0.0f;
            else if (distance * distance / divisor > limit)
                range = limit;
            else
                range = distance * distance / divisor;
            set_points(truncate(range) + entry);
            countsMomentum = false;
        } else {
            int32_t extra = 0;
            const int32_t passCount = passes();
            if (passes() >= 2) base += 10;
            if (scorer != kNone && (passCount >= 2 || (passCount == 1 && test(kStaysLow, scorer) == 1))) {
                call_game(kReadPlayerFrame, load<int16_t>(shotEvent + kEventFrame), 0);
                const uint32_t shooter = object(load<int16_t>(shotEvent + kEventKind));
                if (load<uint8_t>(shooter + kObjectState) == 7 && (shotClass & 6) &&
                    load<uint8_t>(shooter + kObjectActive) == 1 &&
                    (load<uint32_t>(shooter + kObjectAction) == 16 || load<uint32_t>(shooter + kObjectAction) == 12)) {
                    offset = call_game<float>(kEntryOffset, goal);
                    extra = truncate(offset * offset * ((shotClass & 2) ? 10.0f : 5.0f));
                    if (!(shotZone & 0x0C)) base += 20;
                }
            }
            set_points(build_up(base) + extra);
        }
    } else if (type == kType9) {
        // The nearest approach of the defending side's first player (index 11 * (1 - side), probably its keeper)
        // to the ball between the shot and the last event, and the distance.
        constexpr float kFar = 50000000.0f, kTiny = 0x1.ad7f28p-24f;    // 1e-7
        const uint32_t keeper = 4 * multiply_32(kPlayersPerTeam, 1 - scoring_side());
        float nearest = kFar;
        for (int32_t frameNumber = load<int16_t>(shotEvent + kEventFrame);
             frameNumber < load<int16_t>(lastEvent + kEventFrame); ++frameNumber) {
            read_ball(frameNumber);
            call_game(kReadKind3Record, frameNumber, 0);
            const float dz = load<float>(kBallZ) - load<float>(kPlayerZ + keeper);
            const float dx = load<float>(kBallX) - load<float>(kPlayerX + keeper);
            float gap = 0.0f;
            if (!(kTiny > dx * dx + dz * dz)) gap = std::sqrt(dx * dx + dz * dz);
            if (nearest > gap) nearest = gap;
        }
        const float clamped = 0.0f > nearest ? 0.0f : (nearest > kTwo ? kTwo : nearest);
        const int32_t keeperBonus = truncate((kTwo - clamped) * 75.0f);
        int32_t extra;
        if (!(distance > 16.0f) && kTwo > nearest && test(kFrameTest, load<int16_t>(lastEvent + kEventFrame)) == 1) {
            const auto range = [distance] { return 6.0f > distance ? 6.0f : (distance > 16.0f ? 16.0f : distance); };
            const float a = range(), b = range();
            extra = truncate((256.0f - a * b) * 0x1.23d70ap-1f);    // 0.57
            if (!(1.0f > nearest)) extra = truncate(static_cast<float>(extra) * 0.5f);
        } else {
            const auto range = [distance] { return 0.0f > distance ? 0.0f : (distance > 25.0f ? 25.0f : distance); };
            const float a = range(), b = range();
            extra = truncate(a * b / 5.0f);
        }
        set_points(build_up(base) + keeperBonus + extra);
        countsMomentum = false;
    } else {
        int32_t extra = truncate(offset * offset * 5.0f);
        const uint32_t lowClass = shotClass & 0x11;
        // A run or a long shot loses 20% of the entry bonus for a low class, and again when the last frame fails.
        const auto reduce_extra = [&] {
            if (test(kRunStartKind, shot) != 0) return;
            if (lowClass != 0) extra = twenty_percent_off(extra);
            if (test(kFrameTest, load<int16_t>(lastEvent + kEventFrame)) == 0) extra = twenty_percent_off(extra);
        };
        if (type == kType7) {
            const int32_t series = run_series(shot);
            reduce_extra();
            set_points(build_up(base) + series + extra + 25);
        } else if (type == kType8) {
            const int32_t series = run_series(shot);
            const auto square = [distance] { return (distance + -30.0f) * (distance + -30.0f); };
            const float closeness = 0.0f > square() ? 0.0f : (square() > 100.0f ? 100.0f : square());
            const int32_t closenessBonus = truncate(closeness);
            reduce_extra();
            set_points(build_up(base) + series + closenessBonus + extra + 50);
        } else {
            extra = truncate(offset * offset * kTwo);
            if (type == kType11 || type == kType12) {
                set_points(build_up(base) + extra);
            } else if (type == kType10) {
                int32_t bonus = 0;
                if (scorer != kNone && ((shotClass & 2) || test(kClass4AfterKind6, shot) == 1)) bonus = extra;
                if (assist == kNone)
                    base -= 10;
                else
                    base += 5 * clamp_by_calls([&] { return passes() - 1; }, 2);
                set_points(build_up(base) + bonus);
            } else if (type == kType5 || type == kType6) {
                if ((scorerZone & 0x0C) && load<uint8_t>(scorerToucher + kObjectState17) != 25) base -= 20;
                set_points(build_up(base));
            } else if (type == kType2) {
                if (passes() >= 2) base += 30;
                set_points(build_up(base));
            } else if (type == kType1) {
                set_points(20);
            } else if (type == kType4) {
                set_points(build_up(base));
            }
        }
    }

    // The entry bonus of the special mode (0C2E48A0), for the team it names.
    int32_t entryBonusA = 0, entryBonusB = 0;
    if (load<uint32_t>(kBonusEnabled) == 1 && load<uint32_t>(kBonusMode) != 1 &&
        load<uint32_t>(kBonusTeam) == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(shotEvent + 2)))) {
        float factor;
        const uint32_t currentType = load<uint32_t>(kGoalType);
        if (currentType == kType3) {
            if (scorer == kNone &&
                load<int8_t>(firstEvent + kEventTeamSlot) == load<int8_t>(shotEvent + kEventTeamSlot)) {
                factor = test(kShotTestA, shot) == 1 ? 3.0f : kRunFactor;
            } else {
                factor = kTwo;
            }
        } else if (currentType == kType9) {
            factor = test(kShotTestA, shot) == 1 ? 3.5f : kRunFactor;
        } else if (currentType == kType8) {
            factor = 3.0f;
        } else if (currentType == kType7) {
            factor = kRunFactor;
        } else {
            factor = kTwo;
        }
        if (load<uint32_t>(kBonusMode) & 4) {
            constexpr float kLow = 0.5f, kHigh = 0x1.d99998p+1f;    // 3.7
            const float step = load<uint32_t>(kGoalType) == kType3 ? 0.5f : 1.0f;
            const float raised = offset + step;
            const float value = kLow > raised ? kLow : (raised > kHigh ? kHigh : offset + step);
            entryBonusB = truncate((value * value + 10.0f) * factor * kTwo) + 30;
        } else {
            entryBonusA = truncate((offset * offset + 10.0f) * factor) + 15;
        }
    }

    // Momentum of the attack: every touch by the scoring team adds its player's energy (+20 and in full on the
    // shot for a player in state 7, otherwise squared/10 up to 20), a half or a quarter when the next touch is a
    // pass; the shot's kind turns it into a bonus.
    int32_t momentum = 0, kindBonus = 0;
    if (countsMomentum) {
        const bool lowFinish = scorer != kNone && test(kStaysLow, scorer) == 1 && test(kClass4AfterKind6, shot) == 1;
        for (int32_t index = call_game<int32_t>(kAttackStart, goal); index <= shot; ++index) {
            const uint32_t touch = event(index), next = touch + kEventSize;
            if (team_of(touch) != scoring_side()) continue;
            call_game(kReadPlayerFrame, load<int16_t>(touch + kEventFrame), 0);
            const uint32_t toucher = object(load<int16_t>(touch + kEventKind));
            int32_t energy = load<uint8_t>(toucher + kObjectEnergy);
            int32_t gain;
            if (load<uint8_t>(toucher + kObjectState) == 7) {
                energy += 20;
                if (index == shot)
                    gain = energy;
                else if (team_of(next) == scoring_side())
                    gain = energy / 4;
                else
                    gain = energy / 2;
            } else {
                const uint8_t state = load<uint8_t>(toucher + kObjectState);
                if (state == 14 || state == 16) {
                    gain = energy;
                } else {
                    if (energy < 0)
                        energy = 0;
                    else if (energy > 20)
                        energy = 20;
                    gain = game_div(static_cast<int32_t>(multiply_32(energy, energy)), 10);
                }
                if (team_of(next) == scoring_side()) gain = energy / 2;
            }
            momentum += gain;
        }
        const int32_t quarter = momentum / 4, half = momentum / 2, twice = momentum * 2;
        switch (shotKind) {
            case 164: kindBonus = momentum / 8; break;
            case 871: kindBonus = quarter; break;
            case 166:
            case 285:
            case 265:
            case 266:
            case 267:
            case 281:
            case 904:
            case 905: kindBonus = half; break;
            case 872:
            case 264:
            case 900: kindBonus = momentum; break;
            case 282:
            case 283:
            case 284:
            case 882:
            case 883:
            case 884:
            case 276:
            case 277: kindBonus = lowFinish ? half : quarter; break;
            case 901:
            case 902:
            case 903: kindBonus = lowFinish ? momentum : half; break;
            case 286: kindBonus = lowFinish ? half + momentum : half; break;
            case 279:
            case 280: kindBonus = scorer == kNone ? half + momentum : twice + half; break;
            case 287:
                if (shotZone & 0x0C)
                    kindBonus = scorer == kNone ? momentum : half + momentum;
                else
                    kindBonus = twice;
                break;
            default: break;
        }
    }
    const int32_t momentumBonus = momentum < 0 ? 0 : (momentum > 300 ? 300 : momentum);

    // Possession: frames between consecutive events while the scoring team had the ball, in tenths.
    int32_t possession = 0;
    for (int32_t index = 1; index <= count() - 1; ++index) {
        const uint32_t previous = event(index - 1), current = event(index);
        if (team_of(previous) != scoring_side()) continue;
        possession += load<int16_t>(current + kEventFrame) - load<int16_t>(previous + kEventFrame);
    }
    possession = game_div(possession, 10);

    set_points(load<int32_t>(kGoalPoints) + momentumBonus + entryBonusA + entryBonusB + kindBonus + possession);
    store<uint32_t>(kShownType, load<uint32_t>(kGoalType));
    {
        int32_t points;
        if (load<int32_t>(kGoalPoints) < 0)
            points = 0;
        else if (load<int32_t>(kGoalPoints) > 999)
            points = 999;
        else
            points = load<int32_t>(kGoalPoints);
        set_points(points);
    }
    store<float>(kShotDistanceOut, call_game<float>(kShotDistance, goal, shot));
    store<int32_t>(kShotOut, shot);
    store<int32_t>(kScorerOut, scorer);
    const auto copy_ball = [](uint32_t destination) {
        store<float>(destination + 0, load<float>(kBallX));
        store<float>(destination + 4, load<float>(kBallY));
        store<float>(destination + 8, load<float>(kBallZ));
    };
    read_ball(load<int16_t>(shotEvent + kEventFrame));
    copy_ball(kShotBall);
    read_ball(load<int16_t>(event(count() - 1) + kEventFrame));
    copy_ball(kLastBall);

    // Only the side in play counts; a goal needs one of the two sides' slots active (or a clear goal) to stay.
    const uint32_t playSide = load<uint32_t>(load<uint32_t>(context.address + kPlayBlock) + kPlayBlockSide);
    if (static_cast<uint32_t>(game_div(static_cast<int32_t>(playSide), kPlayersPerTeam)) != scoring_side()) {
        store<uint32_t>(kShownType, 14);
        set_points(0);
        return;
    }
    const uint32_t matchRecord = load<uint32_t>(context.address + kMatchRecord);
    const uint32_t firstSlot = matchRecord + kSlots;
    const bool firstSide = load<int8_t>(firstSlot + kSlotActive) != 0 && scoring_side() == 0;
    const bool secondSide = load<int8_t>(firstSlot + kSlotSize + kSlotActive) != 0 && scoring_side() == 1;
    if (call_game<int32_t>(kClearToScore) == 0 && !firstSide && !secondSide) set_points(0);
    if (call_game<int32_t>(kClearToScore) == 0 && load<int32_t>(kGoalPoints) >= 300) {
        store<uint32_t>(kSaveFlags, load<uint32_t>(kSaveFlags) | 0x800);
    }
    const bool newBest = call_game<int32_t>(kClearToScore) == 0 &&
                         !(load<int16_t>(kBest) > load<int32_t>(kGoalPoints)) && load<int32_t>(kGoalPoints) >= 80 &&
                         (firstSide || secondSide);
    if (newBest) {
        constexpr uint32_t kReplayBytes = 19200;
        constexpr uint16_t kChecksumSeed = 103;
        constexpr uint32_t kBestOffset = 38400, kRecordOffset = 38412, kChecksumOffset = 38652;
        store<uint32_t>(kShownType, 13);
        store<int16_t>(kBest, static_cast<int16_t>(load<int32_t>(kGoalPoints)));
        store<int16_t>(kTries, 0);
        store<uint8_t>(kGoalFlags, static_cast<uint8_t>(load<uint8_t>(kGoalFlags) | 1));
        store<uint8_t>(kGoalFlags2, static_cast<uint8_t>(load<uint8_t>(kGoalFlags2) | 1));
        // Flag 16 of the scoring side's slot set, the other side's cleared.
        const auto slot_flags = [&context](uint32_t side) {
            return load<uint32_t>(context.address + kMatchRecord) + kSlots + kSlotSize * side + kSlotFlags;
        };
        {
            const uint32_t flags = slot_flags(scoring_side());
            store<uint32_t>(flags, load<uint32_t>(flags) | 0x10);
        }
        {
            const uint32_t slots = load<uint32_t>(context.address + kMatchRecord) + kSlots;
            const uint32_t flags = slots + kSlotSize * (1 - scoring_side()) + kSlotFlags;
            store<uint32_t>(flags, load<uint32_t>(flags) & ~0x10u);
        }
        store<uint8_t>(kReplayState, 2);
        call_game(kReplayCommand, 6, 0);
        const uint32_t replay = call_game<uint32_t>(kReplayRecordAddress, 0, load<uint16_t>(kReplayFrame));
        call_game(kCopyWords, replay, 0, kReplayBytes);
        call_game(kCopyWords, kBest, kBestOffset, 6);
        call_game(kCopyWords, kGoalRecordData, kRecordOffset, kGoalRecordSize);
        uint16_t checksum = kChecksumSeed;
        for (uint32_t word = replay; word < replay + kReplayBytes; word += 2) {
            checksum = static_cast<uint16_t>(checksum + load<uint16_t>(word));
        }
        store<uint16_t>(checksumWord, checksum);
        call_game(kCopyWords, checksumWord, kChecksumOffset, 2);
    } else {
        if (load<int32_t>(kGoalPoints) >= 200 && (firstSide || secondSide)) {
            store<uint8_t>(kGoalFlags, static_cast<uint8_t>(load<uint8_t>(kGoalFlags) | 4));
        }
        store<int16_t>(kTries, static_cast<int16_t>(load<int16_t>(kTries) + 1));
        call_game(kCopyWords, kBest, 38400, 6);
    }
    const int32_t points = load<int32_t>(kGoalPoints);
    call_game(kTeamStatAdd, scoring_side(), points);
}

// goal_conceding_keeper_state_high: whether, at replay frame `frame` (at least 16), the conceding team's first player
// (index 11 * the side that did not score) is in a state of 75 or more: the replay frame is read, the player's entry of
// 0C29DDA4 picks an entry of the controller's object table, and its byte +17 is compared. MACL is saved and restored
// around the product, as the original does.
int32_t conceding_keeper_state_high(uint32_t goal, int32_t frame, ContextPointer context) {
    constexpr uint32_t kReplayObjectIndices = 0x0C29DDA4;   // u32 object table index per player
    constexpr int32_t kFirstFrame = 16;
    constexpr uint8_t kHighState = 75;
    const SavedMacl savedMacl;
    // Saved r13, pr, MACL and a local.
    GuestFrame stack(16);
    const uint32_t scoringSide = bitfield_extract_s16(goal + kScoringSideField, kScoringSideBits);
    const uint32_t keeper = multiply_32(kPlayersPerTeam, 1 - scoringSide);
    call_game(kReadPlayerFrame, frame >= kFirstFrame ? frame : kFirstFrame, 0);
    const uint32_t objectIndex = load<uint32_t>(kReplayObjectIndices + 4 * keeper);
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kObjectTable) + 4 * objectIndex);
    return load<uint8_t>(object + kObjectState17) >= kHighState ? 1 : 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D7848, goal_evaluate_score, game::match::goal_evaluate_score)
VS2_GAME_FUNCTION(0x0C0DA06A, goal_conceding_keeper_state_high, game::match::conceding_keeper_state_high)
