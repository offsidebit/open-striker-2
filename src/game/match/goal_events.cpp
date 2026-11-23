// Goal-of-the-day scoring helpers over the goal record's event list.
//
// The goal record (see replay_build_goal_record) holds an event count in the
// low five bits of byte +0x0A and, from +0x18, 12-byte events: the capture
// frame where the event starts (s16 +0), the side (s8 +2) and an index (s16
// +4) into the controller's +0x38 table, whose records carry a kind byte at
// +0x10. An event spans the frames up to the next event's start. The replay
// helpers called per frame (replay_read_kind1_record, replay_read_player_frame, replay_read_kind3_record) load
// that frame's capture data into globals that these functions then test.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kLoadFrameState = 0x0C0D09F8;     // replay_read_kind1_record(frame, 0)
constexpr uint32_t kLoadFrameBall = 0x0C0D0EF6;      // replay_read_player_frame(frame, 0)
constexpr uint32_t kLoadFrameOwner = 0x0C0D1696;     // replay_read_kind3_record(frame, 0)
constexpr uint32_t kEventScore = 0x0C0D9BA0;         // goal_event_scores(record, event): 1 when it scores
constexpr uint32_t kLastEventOfChain = 0x0C0D9704;   // goal_attack_start(record): event index
constexpr uint32_t kFormatScore = 0x0C0D9EE8;        // goal_score_run_points(record, from, to, factor): points
constexpr uint32_t kClassifyEvent = 0x0C0D98C8;      // goal_classify_event(record, index, last)
constexpr uint32_t kEventKindCheck = 0x0C0D9CD0;     // goal_event_kind_check(record, index)
constexpr uint32_t kCountFlagged = 0x0C0D9B38;       // goal_count_flagged_frames(record, first, last)

constexpr uint32_t kFrameFlag = 0x0C29DD3C;          // u32 loaded per frame: 1 in the tested state
constexpr uint32_t kFrameHeight = 0x0C29DD2C;        // float loaded per frame (the ball's height)
constexpr uint32_t kFrameOwnerFlag = 0x0C29E050;     // s8 loaded per frame
constexpr uint32_t kFrameOwnerSide = 0x0C29E052;     // s8 loaded per frame
constexpr uint32_t kFrameBallX = 0x0C29DD28;         // float loaded per frame
constexpr uint32_t kFrameBallZ = 0x0C29DD30;         // float loaded per frame

constexpr uint32_t kEvents = 0x18, kEventSize = 12;
constexpr uint32_t kEventFrame = 0, kEventSide = 2, kEventKind = 4;
constexpr uint32_t kKindTable = 0x38, kKindByte = 0x10;

uint32_t event_at(uint32_t record, int32_t index) {
    return record + kEvents + kEventSize * static_cast<uint32_t>(index);
}

int16_t event_frame(uint32_t event) { return load<int16_t>(event + kEventFrame); }

// Number of events less two, as the loops bound it.
int32_t last_event_bound(uint32_t record) { return (load<int8_t>(record + 0x0A) & 0x1F) - 2; }

// The kind table entry of an event (the record holding its kind byte).
uint32_t kind_entry(ContextPointer context, uint32_t event) {
    const uint32_t table = load<uint32_t>(context.address + kKindTable);
    return load<uint32_t>(table + 4 * static_cast<uint32_t>(load<int16_t>(event + kEventKind)));
}

uint8_t event_kind(ContextPointer context, uint32_t event) {
    return load<uint8_t>(kind_entry(context, event) + kKindByte);
}

// Players are numbered 0..21 across both sides: side / 11 is the player's team.
constexpr int32_t kPlayersPerTeam = 11;

int32_t team_of(int32_t player) { return game_div(player, kPlayersPerTeam); }

// The scoring team: the two bits at bit 10 of the record's halfword at +0x0A
// (above the event count).
int32_t scoring_team(uint32_t record) {
    constexpr uint32_t kScoringTeamField = 0x0402;     // offset 4 (+16), width 2
    return static_cast<int32_t>(bitfield_extract_s16(record + 0x0A, kScoringTeamField));
}

// The first player number of the team that did not score (presumably its keeper).
int32_t defending_first_player(uint32_t record) { return (1 - scoring_team(record)) * kPlayersPerTeam; }

}  // namespace

// goal_event_kind_check: loads the ball data of event `index`'s first frame and
// returns 1 when the event's kind is 18, 10 or 14.
int32_t goal_event_kind_check(ContextPointer context, uint32_t record, int32_t index) {
    // Saved r12, r13 and pr.
    GuestFrame frame(12);
    const uint32_t event = event_at(record, index);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
    const uint8_t kind = event_kind(context, event);
    return kind == 18 || kind == 10 || kind == 14 ? 1 : 0;
}

// goal_count_flagged_frames: counts the frames strictly between the starts of events
// `first` and `last` - excluding the frame just before `last` - whose state
// flag is 1.
int32_t goal_count_flagged_frames(uint32_t record, int32_t first, int32_t last) {
    // Saved r9..r13 and pr.
    GuestFrame frame(24);
    const uint32_t lastEvent = event_at(record, last);
    int32_t count = 0;
    int32_t current = event_frame(event_at(record, first));
    for (;;) {
        ++current;
        if (current >= event_frame(lastEvent) - 1) break;
        call_game(kLoadFrameState, current, 0);
        if (load<int32_t>(kFrameFlag) == 1) ++count;
    }
    return count;
}

// goal_event_stays_low: 1 when the ball's height never rises more than 0.8 above
// its height at the start of event `index` during that event, else 0.
int32_t goal_event_stays_low(uint32_t record, int32_t index) {
    constexpr float kMaxRise = 0x1.999998p-1f;    // 0.8 as the game stores it (0x3F4CCCCC)
    // Saved r8..r13, fr15, pr and a local (the next event's address).
    GuestFrame frame(36);
    const uint32_t event = event_at(record, index);
    const uint32_t next = event + kEventSize;
    store<uint32_t>(frame[0], next);
    call_game(kLoadFrameState, static_cast<int32_t>(event_frame(event)), 0);
    const float limit = load<float>(kFrameHeight) + kMaxRise;
    for (int32_t current = event_frame(event); current < event_frame(next); ++current) {
        call_game(kLoadFrameState, current, 0);
        if (load<float>(kFrameHeight) > limit) return 0;
    }
    return 1;
}

// goal_score_runs: sums the points of each run of events by one side, from the
// event goal_attack_start picks to the last one: a run ends where the side
// changes or at the last event (unless it is the run's own start).
int32_t goal_score_runs(uint32_t record, float factor) {
    // Saved r10..r13, fr15 and pr.
    GuestFrame frame(24);
    int32_t total = 0;
    int32_t runStart = call_game<int32_t>(kLastEventOfChain, record);
    int32_t side = load<int8_t>(event_at(record, runStart) + kEventSide);
    for (int32_t i = runStart; !(i > last_event_bound(record)); ++i) {
        const uint32_t event = event_at(record, i);
        if (load<int8_t>(event + kEventSide) == side) {
            if (i == runStart) continue;
            if (last_event_bound(record) != i) continue;
        }
        total += call_game<int32_t>(kFormatScore, record, runStart, i, factor);
        side = load<int8_t>(event + kEventSide);
        runStart = i;
    }
    return total;
}

// goal_count_pass_events: the number of events that score, plus - for the
// first event, when it does not score and is of kind 6, 3 or 7 - one if any
// second frame of it has the owner flag set for the event's side.
int32_t goal_count_pass_events(ContextPointer context, uint32_t record) {
    // Saved r8..r13 and pr.
    GuestFrame frame(28);
    int32_t count = 0;
    for (int32_t i = 0; i < last_event_bound(record); ++i) {
        if (call_game<int32_t>(kEventScore, record, i) == 1) {
            ++count;
            continue;
        }
        if (i != 0) continue;
        const uint32_t event = event_at(record, i);
        const uint32_t next = event + kEventSize;
        call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
        const uint8_t kind = event_kind(context, event);
        if (!(kind == 6 || kind == 3 || kind == 7)) continue;
        for (int32_t current = event_frame(event); current < event_frame(next); current += 2) {
            call_game(kLoadFrameOwner, current, 0);
            if (load<int8_t>(kFrameOwnerFlag) == 1 &&
                load<int8_t>(event + kEventSide) == load<int8_t>(kFrameOwnerSide)) {
                ++count;
                break;
            }
        }
    }
    return count;
}

// goal_classify_event: classifies event `index` of the scoring team's attack
// (`last` is the last event the caller considers). It returns 1 when the event
// does not qualify - the same player also has the next event (or `last` is
// reached and the player number is -2), or this event or the next one (the
// scoring team itself after `last`) belongs to the other team - and otherwise
// a class from the event's kind, the previous events and the frames between:
// 2, 4, 8 or 16 (1 when none applies).
int32_t goal_classify_event(ContextPointer context, uint32_t record, int32_t index, int32_t last) {
    constexpr int32_t kNoPlayer = -2;
    constexpr int16_t kMaxKindIndex = 928;
    // Saved r8..r13, pr and a local.
    GuestFrame frame(32);
    const uint32_t event = event_at(record, index);
    const uint32_t next = index == last ? 0 : event + kEventSize;
    int32_t nextTeam, nextPlayer;
    if (index == last) {
        nextTeam = scoring_team(record);
        nextPlayer = kNoPlayer;
    } else {
        nextPlayer = load<int8_t>(next + kEventSide);
        nextTeam = team_of(nextPlayer);
    }
    const int32_t player = load<int8_t>(event + kEventSide);
    if (player == nextPlayer) return 1;
    if (team_of(player) != scoring_team(record)) return 1;
    if (nextTeam != scoring_team(record)) return 1;

    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
    const uint32_t entry = kind_entry(context, event);
    if (call_game<int32_t>(kEventKindCheck, record, index) == 1) {
        return load<uint8_t>(entry + kKindByte) == 18 ? 1 : 2;
    }

    // The first event of the record (when more follow): kind 3 is class 2 when
    // the event's player owns the ball in any second frame up to the next event.
    if (index == 0 && last != 0) {
        if (load<uint8_t>(entry + kKindByte) != 3) return 1;
        for (int32_t current = event_frame(event); current < event_frame(next); current += 2) {
            call_game(kLoadFrameOwner, current, 0);
            if (load<int8_t>(kFrameOwnerFlag) == 1 &&
                load<int8_t>(kFrameOwnerSide) == load<int8_t>(event + kEventSide)) {
                return 2;
            }
        }
        return 1;
    }

    const uint8_t kind = load<uint8_t>(entry + kKindByte);
    const int32_t previousIndex = index - 1;
    const uint32_t previous = event_at(record, previousIndex);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(previous)), 0);
    // The original also divides the previous player's number and reads the
    // scoring team here, but returns 2 whatever they compare to.
    if (load<int8_t>(previous + kEventSide) != load<int8_t>(event + kEventSide) && (kind == 3 || kind == 7)) return 2;

    // Class from the frames flagged between the previous event and this one.
    const auto flagged_class = [&]() {
        const int32_t flagged = call_game<int32_t>(kCountFlagged, record, previousIndex, index);
        return flagged == 0 ? 4 : flagged == 1 ? 8 : 16;
    };
    if (index == 1) {
        const uint32_t previousEntry = kind_entry(context, previous);
        if (kind == 5 || kind == 6) return 4;
        if (load<uint8_t>(previousEntry + kKindByte) != 4) return 1;
        return flagged_class();
    }
    if (load<int8_t>(event_at(record, index - 2) + kEventSide) == load<int8_t>(event + kEventSide)) return 1;
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(previous)), 0);
    const int16_t previousKindIndex = load<int16_t>(previous + kEventKind);
    const uint32_t previousEntry = kind_entry(context, previous);
    if (previousEntry == 0 || previousKindIndex < 0 || previousKindIndex > kMaxKindIndex) return 1;
    const uint8_t previousKind = load<uint8_t>(previousEntry + kKindByte);
    if (!(previousKind == 5 || previousKind == 6 || previousKind == 4)) return 1;
    return flagged_class();
}

// goal_attack_start: walks back from the last event over the scoring team's
// attack and returns the index just after the event where it began - an
// event by the other team, unless it was a kind-20 touch by that team's first
// player or a kind-3 event classified with bit 1 - or 0 when the attack spans
// the whole record.
int32_t goal_attack_start(ContextPointer context, uint32_t record) {
    // The original saves MACL: its own multiply and its callees' leave it as found.
    SavedMacl savedMacl;
    // Saved r8..r13, pr, MACL and two locals.
    GuestFrame frame(40);
    for (int32_t index = last_event_bound(record); index >= 0; --index) {
        const uint32_t event = event_at(record, index);
        call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
        const uint8_t kind = event_kind(context, event);
        const int32_t player = load<int8_t>(event + kEventSide);
        if (team_of(player) == scoring_team(record)) continue;
        if (player == defending_first_player(record) && kind == 20) continue;
        const int32_t eventClass = call_game<int32_t>(kClassifyEvent, record, index, last_event_bound(record));
        if ((eventClass & 2) != 0 && kind == 3) continue;
        return index + 1;
    }
    return 0;
}

// goal_first_scorer_event_late: 1 when the first event by the scoring team is
// not where goal_attack_start puts the start of the attack, else 0.
int32_t goal_first_scorer_event_late(uint32_t record) {
    // Saved r8, r12, r13 and pr.
    GuestFrame frame(16);
    int32_t index = 0;
    while (!(index > last_event_bound(record))) {
        if (team_of(load<int8_t>(event_at(record, index) + kEventSide)) == scoring_team(record)) break;
        ++index;
    }
    return call_game<int32_t>(kLastEventOfChain, record) == index ? 0 : 1;
}

// goal_other_team_after_scorer: 1 when, after the scoring team's first event,
// an event by the other team follows, else 0.
int32_t goal_other_team_after_scorer(uint32_t record) {
    int32_t index = 0;
    while (!(index > last_event_bound(record))) {
        if (team_of(load<int8_t>(event_at(record, index) + kEventSide)) == scoring_team(record)) break;
        ++index;
    }
    for (; !(index > last_event_bound(record)); ++index) {
        if (team_of(load<int8_t>(event_at(record, index) + kEventSide)) != scoring_team(record)) return 1;
    }
    return 0;
}

// goal_event_scores: 1 when event `index` and the next one form a scoring move
// of the scoring team: two different players of that team, where the kinds
// and goal_classify_event qualify the move and the event either opens the
// record, passes goal_event_kind_check, is of kind 3 or 7, or is followed by
// a kind-20 event.
int32_t goal_event_scores(ContextPointer context, uint32_t record, int32_t index) {
    SavedMacl savedMacl;
    // Saved r8..r13, pr, MACL and two locals.
    GuestFrame frame(40);
    const uint32_t event = event_at(record, index);
    const uint32_t next = event + kEventSize;
    const int32_t player = load<int8_t>(event + kEventSide);
    if (player == load<int8_t>(next + kEventSide)) return 0;
    if (team_of(player) != scoring_team(record)) return 0;

    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
    const uint8_t kind = event_kind(context, event);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(next)), 0);
    const uint8_t nextKind = event_kind(context, next);
    const int32_t nextPlayer = load<int8_t>(next + kEventSide);

    // A kind-7 event followed by one of kind 7, 6 or 4 by the scoring team
    // qualifies at once; otherwise the next event is checked.
    const bool nextByScorers = team_of(nextPlayer) == scoring_team(record);
    const bool immediate = nextByScorers && (kind != 7 || nextKind == 7 || nextKind == 6 || nextKind == 4);
    if (!immediate && !(nextPlayer == defending_first_player(record) && nextKind == 20)) {
        const int32_t nextClass = call_game<int32_t>(kClassifyEvent, record, index + 1, last_event_bound(record));
        if ((nextClass & 2) == 0 || nextKind != 3) return 0;
    }

    if (index == 0) return 1;
    if (call_game<int32_t>(kEventKindCheck, record, index) == 1) return 1;
    if (kind == 3 || kind == 7) return 1;
    return nextKind == 20 ? 1 : 0;
}

// goal_event_feeds_scorers: 0 when event `index` is of kind 7, 14 or 18;
// otherwise 1 when the next event's player is on the scoring team, else 0.
int32_t goal_event_feeds_scorers(ContextPointer context, uint32_t record, int32_t index) {
    // Saved r8, r11..r13, pr and a local.
    GuestFrame frame(24);
    const uint32_t event = event_at(record, index);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
    const uint8_t kind = event_kind(context, event);
    if (kind == 7 || kind == 14 || kind == 18) return 0;
    return team_of(load<int8_t>(event + kEventSize + kEventSide)) == scoring_team(record) ? 1 : 0;
}

// goal_shot_distance: the horizontal distance the ball travelled from the start
// of event `index` to the start of the last event - 0 for a kind-4 event or a
// distance whose square is below 1e-7.
float goal_shot_distance(ContextPointer context, uint32_t record, int32_t index) {
    constexpr float kMinSquare = 0x1.ad7f28p-24f;     // 1e-7 as the game stores it (0x33D6BF94)
    // Saved r12, r13, fr13..fr15, pr and two locals.
    GuestFrame frame(32);
    const uint32_t event = event_at(record, index);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
    if (event_kind(context, event) == 4) return 0.0f;
    call_game(kLoadFrameState, static_cast<int32_t>(event_frame(event_at(record, last_event_bound(record) + 1))), 0);
    const float endZ = load<float>(kFrameBallZ), endX = load<float>(kFrameBallX);
    call_game(kLoadFrameState, static_cast<int32_t>(event_frame(event)), 0);
    const float dz = load<float>(kFrameBallZ) - endZ;
    const float dx = load<float>(kFrameBallX) - endX;
    const float square = dx * dx + dz * dz;
    if (kMinSquare > square) return 0.0f;
    return std::sqrt(square);
}

// goal_entry_offset: the distance of the point where the ball entered the goal
// from the centre of the goal mouth (height 1.22, lateral 0). The point is the
// one recorded at 0C2E48B4/0C2E48B8 when that record is valid for the last
// event's player, else the ball's position at the last event.
float goal_entry_offset(uint32_t record) {
    constexpr float kMouthCentreHeight = 0x1.3851eap+0f;   // 1.22 as the game stores it (0x3F9C28F5)
    constexpr float kMinSquare = 0x1.ad7f28p-24f;          // 1e-7 (0x33D6BF94)
    constexpr uint32_t kEntryValid = 0x0C2E48A0;           // u32, 1 when the entry point below is set
    constexpr uint32_t kEntryIgnored = 0x0C2E48AC;         // u32, 1 to ignore it
    constexpr uint32_t kEntryPlayer = 0x0C2E48B0;          // u32 player number it belongs to
    constexpr uint32_t kEntryHeight = 0x0C2E48B4, kEntryLateral = 0x0C2E48B8;   // floats
    // Saved r13 and pr.
    GuestFrame frame(8);
    const uint32_t lastEvent = event_at(record, last_event_bound(record) + 1);
    float height, lateral;
    if (load<uint32_t>(kEntryValid) == 1 && load<uint32_t>(kEntryIgnored) != 1 &&
        load<int32_t>(kEntryPlayer) == load<int8_t>(lastEvent + kEventSide)) {
        height = load<float>(kEntryHeight);
        lateral = load<float>(kEntryLateral);
    } else {
        call_game(kLoadFrameState, static_cast<int32_t>(event_frame(lastEvent)), 0);
        height = load<float>(kFrameHeight);
        lateral = load<float>(kFrameBallZ);
    }
    // Written as the original computes it (0 - x, not -x, matters for the sign of a NaN).
    const float dLateral = 0.0f - lateral;
    const float dHeight = kMouthCentreHeight - height;
    const float square = dHeight * dHeight + dLateral * dLateral;
    if (kMinSquare > square) return 0.0f;
    return std::sqrt(square);
}

// goal_event_class4_after_kind6: 1 when goal_classify_event (with every event
// of the record considered) gives event `index` class 4 and the event before it
// is of kind 6, else 0. The previous event's first frame is loaded before its
// kind is read, as everywhere here.
int32_t goal_event_class4_after_kind6(ContextPointer context, uint32_t record, int32_t index) {
    constexpr uint32_t kClassFour = 4;
    constexpr uint8_t kKindSix = 6;
    // Saved r12, r13, pr and a local.
    GuestFrame frame(16);
    const int32_t lastEvent = (load<int8_t>(record + 0x0A) & 0x1F) - 1;
    const uint32_t eventClass = call_game<uint32_t>(kClassifyEvent, record, index, lastEvent);
    if ((eventClass & 0xFF & kClassFour) == 0) return 0;
    const uint32_t previous = event_at(record, index - 1);
    call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(previous)), 0);
    return event_kind(context, previous) == kKindSix ? 1 : 0;
}

// goal_run_start_kind_check: walks back from event `index` to the start of the
// scoring team's run of events leading to it - the event right after the last
// earlier event by a player of the other team - and returns 1 when that event
// is of kind 4, 6, 3 or 7, 0 otherwise or when the run reaches the first event.
int32_t goal_run_start_kind_check(ContextPointer context, uint32_t record, int32_t index) {
    // Saved r8..r13, pr and a local.
    GuestFrame frame(32);
    // The original walks event addresses down and stops at the first event
    // (an unsigned address comparison).
    for (uint32_t event = event_at(record, index); event > record + kEvents; event -= kEventSize) {
        const uint32_t previous = event - kEventSize;
        if (team_of(load<int8_t>(previous + kEventSide)) == scoring_team(record)) continue;
        call_game(kLoadFrameBall, static_cast<int32_t>(event_frame(event)), 0);
        const uint8_t kind = event_kind(context, event);
        return kind == 4 || kind == 6 || kind == 3 || kind == 7 ? 1 : 0;
    }
    return 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D9CD0, goal_event_kind_check, game::match::goal_event_kind_check)
VS2_GAME_FUNCTION(0x0C0D9B38, goal_count_flagged_frames, game::match::goal_count_flagged_frames)
VS2_GAME_FUNCTION(0x0C0DA0BE, goal_event_stays_low, game::match::goal_event_stays_low)
VS2_GAME_FUNCTION(0x0C0D9E56, goal_score_runs, game::match::goal_score_runs)
VS2_GAME_FUNCTION(0x0C0D9D9E, goal_count_pass_events, game::match::goal_count_pass_events)
VS2_GAME_FUNCTION(0x0C0D98C8, goal_classify_event, game::match::goal_classify_event)
VS2_GAME_FUNCTION(0x0C0D9704, goal_attack_start, game::match::goal_attack_start)
VS2_GAME_FUNCTION(0x0C0D97C2, goal_first_scorer_event_late, game::match::goal_first_scorer_event_late)
VS2_GAME_FUNCTION(0x0C0D9830, goal_other_team_after_scorer, game::match::goal_other_team_after_scorer)
VS2_GAME_FUNCTION(0x0C0D9BA0, goal_event_scores, game::match::goal_event_scores)
VS2_GAME_FUNCTION(0x0C0D9D1A, goal_event_feeds_scorers, game::match::goal_event_feeds_scorers)
VS2_GAME_FUNCTION(0x0C0D8BB0, goal_shot_distance, game::match::goal_shot_distance)
VS2_GAME_FUNCTION(0x0C0D8C9C, goal_entry_offset, game::match::goal_entry_offset)
VS2_GAME_FUNCTION(0x0C0DA1E0, goal_event_class4_after_kind6, game::match::goal_event_class4_after_kind6)
VS2_GAME_FUNCTION(0x0C0DA23A, goal_run_start_kind_check, game::match::goal_run_start_kind_check)
