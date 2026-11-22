// Small checks on the match state (the record behind the controller's +0x34,
// whose s16 at +0x10 is the match mode and whose word at +0x20 is a frame
// counter) and on the match record. The controller is reached through the
// "current object" register (see match_record.h).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

// Offsets of the controller's pointers used here.
constexpr uint32_t kWorldPointer = 4;       // object with the ball and the world state
constexpr uint32_t kWorldMarker = 14752;    // word of the world object, -2 when unset, 0xFE in its low byte when idle

}  // namespace

// match_check_pos_cond: stores 0 in the 16-bit word at 0C2CB0CC while the match state
// is in field 3 with a mode above 10 other than 19, and 1 otherwise.
void match_check_pos_cond(ContextPointer context) {
    constexpr uint32_t kResult = 0x0C2CB0CC;
    constexpr uint32_t kFieldOffset = 4, kModeOffset = 0x10;
    constexpr int16_t kField = 3, kModeAbove = 10, kModeExcluded = 19;
    const uint32_t state = MatchContext(context).match_state();
    const int16_t mode = load<int16_t>(state + kModeOffset);
    const bool blocked = load<int16_t>(state + kFieldOffset) == kField && mode > kModeAbove && mode != kModeExcluded;
    store<uint16_t>(kResult, blocked ? 0 : 1);
}

// match_mode_transition: once the world object's marker word is not -2, moves the mode
// word at `mode` on: 10 becomes 11, anything else 5.
void mode_transition(ContextPointer context, uint32_t mode) {
    constexpr int32_t kNone = -2, kFrom = 10, kTo = 11, kDefault = 5;
    if (load<int32_t>(load<uint32_t>(context.address + kWorldPointer) + kWorldMarker) == kNone) return;
    store<int32_t>(mode, load<int32_t>(mode) == kFrom ? kTo : kDefault);
}

// match_read_side_values: reads the two side values (match record bytes +0x2C and
// +0x50) into the words at `first` and `second`; when the byte at +0x23 is not
// 255 one of the two is replaced by 37 plus 1, or 2 when the word at 0C2855CC
// is set (the first when that byte is 0). Returns the sum of two table
// entries (0C17B6F8, 8 bytes per entry) plus 72, but at least 190.
int32_t read_side_values(ContextPointer context, uint32_t first, uint32_t second) {
    constexpr uint32_t kSideA = 44, kSideB = 80, kActive = 35;
    constexpr uint32_t kFlagWord = 0x0C2855CC, kTable = 0x0C17B6F8;
    constexpr uint8_t kInactive = 255;
    constexpr int32_t kBase = 37, kBonus = 72, kMinimum = 190;
    const uint32_t record = load<uint32_t>(context.address + 12);
    const uint8_t active = static_cast<uint8_t>(load<int8_t>(record + kActive));
    store<int32_t>(first, load<int8_t>(record + kSideA));
    store<int32_t>(second, load<int8_t>(load<uint32_t>(context.address + 12) + kSideB));
    if (active != kInactive) {
        const int32_t value = kBase + (load<uint32_t>(kFlagWord) != 0 ? 2 : 1);
        store<int32_t>(active == 0 ? first : second, value);
    }
    const int32_t second_entry = load<int32_t>(kTable + 8 * load<uint32_t>(second));
    const int32_t first_entry = load<int32_t>(kTable + 8 * load<uint32_t>(first));
    const int32_t result = first_entry + second_entry + kBonus;
    return result >= kMinimum ? result : kMinimum;
}

// stat_record_kind_count: counts one event of `kind` (clamped above at 4) in the 16-bit
// table at 0C2DB4B4+0xBA. A kind of 4 while the current slot is in state 37
// also counts in the word table at +0x8E0, indexed by a word of the table at
// 0C2C023C.
void stat_record_kind_count(ContextPointer context, int32_t kind) {
    constexpr uint32_t kStats = 0x0C2DB4B4, kKindTable = 186, kWordTable = 2272;
    constexpr uint32_t kSlotWords = 0x0C2C023C;
    constexpr int32_t kLastKind = 4, kStateCounted = 37;
    if (kind >= kLastKind) kind = kLastKind;
    const uint32_t counter = kStats + kKindTable + 2 * static_cast<uint32_t>(kind);
    store<uint16_t>(counter, static_cast<uint16_t>(load<int16_t>(counter) + 1));
    if (kind != kLastKind) return;
    const MatchRecord record(context);
    const uint32_t current = static_cast<uint32_t>(static_cast<int32_t>(record.current_slot()));
    if (record.slot(current).state() != kStateCounted) return;
    const uint32_t word = kStats + kWordTable + 4 * load<uint32_t>(kSlotWords + 4 * current);
    store<uint32_t>(word, load<uint32_t>(word) + 1);
}

// match_counter_reset_check: decides whether the match state's frame counter (+0x20) is
// reset to 0. Nothing happens while the world object's marker byte is 254, or
// while the counter is already past the limit of the mode (793 and 810 in
// the penalty mode, 30 in mode 9). Otherwise the counter restarts when a
// rule byte asks for it (1: below 703 frames and the owner's float at +0x94
// above 5; 7: the owner's float at +0x470 within 16 of zero) or when none of
// the three flag words of the owner's table entry (0C192EC8, 44 bytes) share
// a bit with the controller's mask.
void counter_reset_check(ContextPointer context) {
    constexpr uint32_t kCounter = 0x20, kModeOffset = 0x10;
    constexpr uint32_t kRulesPointer = 28, kRulesByte = 204;
    constexpr uint32_t kSideOwnerPointer = 8, kSideOwnerIndex = 176, kOwnerExtra = 0xD00, kOwnerFloat = 148;
    constexpr uint32_t kOwnerTable = 92, kMask = 60, kFlagTable = 0x0C192EC8, kFlagEntrySize = 44;
    constexpr uint32_t kPlayerX = 0x470;
    constexpr uint8_t kIdleMarker = 254;
    constexpr int16_t kModePenalty = 10, kModeOther = 9;
    constexpr int32_t kPenaltyLimitA = 793, kPenaltyLimitB = 810, kOtherLimit = 30, kRestartLimit = 703;
    constexpr uint8_t kRuleFrames = 1, kRuleDistance = 7, kRuleHeld = 8;
    constexpr float kOwnerThreshold = 5.0f, kDistanceThreshold = 16.0f;

    const MatchContext controller(context);
    const uint32_t state = controller.match_state();
    const uint32_t marker = load<uint32_t>(load<uint32_t>(context.address + kWorldPointer) + kWorldMarker);
    const uint8_t rule = load<uint8_t>(load<uint32_t>(context.address + kRulesPointer) + kRulesByte);
    if ((marker & 0xFF) == kIdleMarker) return;

    const int16_t mode = load<int16_t>(state + kModeOffset);
    if (mode == kModePenalty) {
        const uint8_t ruleAgain = load<uint8_t>(load<uint32_t>(context.address + kRulesPointer) + kRulesByte);
        if (load<int32_t>(state + kCounter) > kPenaltyLimitA && ruleAgain == kRuleHeld) return;
        if (load<int32_t>(state + kCounter) > kPenaltyLimitB) return;
    } else if (mode == kModeOther) {
        if (load<int32_t>(state + kCounter) > kOtherLimit) return;
    }

    // The side the original works with: the marker's low byte, turned into
    // "is it the first" when the record's byte at +0x18 is clear.
    const uint32_t index = marker & 0xFF;
    uint32_t side = index;
    if (MatchRecord(context).slot(index).byte_18() == 0) side = index == 0 ? 1 : 0;

    const auto owner_player = [&]() {
        return controller.player(load<uint32_t>(load<uint32_t>(context.address + kSideOwnerPointer) + kSideOwnerIndex));
    };
    if (rule == kRuleFrames && !(load<int32_t>(state + kCounter) >= kRestartLimit)) {
        const uint32_t extra = load<uint32_t>(owner_player() + kOwnerExtra);
        if (load<float>(extra + kOwnerFloat) > kOwnerThreshold) store<uint32_t>(state + kCounter, 0);
    }
    if (rule == kRuleDistance) {
        const float distance = std::fabs(load<float>(owner_player() + kPlayerX));
        if (kDistanceThreshold > distance) store<uint32_t>(state + kCounter, 0);
    }

    const uint32_t owner = load<uint32_t>(context.address + kOwnerTable + 4 * (side & 0xFF));
    const uint32_t entry = kFlagTable + kFlagEntrySize * load<uint32_t>(owner);
    const uint32_t mask = load<uint32_t>(context.address + kMask);
    if ((load<uint32_t>(entry + 8) & mask) == 0 && (load<uint32_t>(entry + 12) & mask) == 0 &&
        (load<uint32_t>(entry + 16) & mask) == 0) {
        return;
    }
    store<uint32_t>(state + kCounter, 0);
}


// match_late_lead_check: a late-match check on the side not in possession (the other
// of the match record's current slot). When scoring is not clear
// (goal_is_clear_to_score is not 1), the record's mode byte is 0, the match
// clock (state +48) is past 900, the other side's slot state is 37 and its
// flag in 0C2C023C is 1, a threshold is built from: the current side's share
// of the two teams' +912 counts (in percent, clamped to 50..60, minus 50,
// times 120), half the 0C17B620 entry chosen by sub_0c113164, and 600 per
// goal of lead (0..3) of the current side over the other. Once the clock
// passes it - and only while the current side is not behind - the event at
// 0C2E4720 becomes 19 for 30 frames (the previous one saved to 0C2E472C), the
// other side's word +16+4*side of the record grows by 5, and the flags in
// 0C2C0248 (per side) and 0C2C0244 are set under further conditions. What
// the event means in the game is not established.
void late_lead_check(ContextPointer context) {
    constexpr uint32_t kClearToScore = 0x0C0ACD7C;     // goal_is_clear_to_score() -> 1 when clear
    constexpr uint32_t kPickEntry = 0x0C113164;        // match_phase_stat_code() -> u8 index
    constexpr uint32_t kSideFlags = 0x0C2C023C;        // s32 per side
    constexpr uint32_t kEntryTable = 0x0C17B620;       // s32 per index
    constexpr uint32_t kEvent = 0x0C2E4720, kEventTimer = 0x0C2E4724, kPreviousEvent = 0x0C2E472C;
    constexpr uint32_t kSideMarks = 0x0C2C0248;        // s32 per side
    constexpr uint32_t kLateMark = 0x0C2C0244;         // s32
    constexpr uint32_t kClock = 48;                    // s32 in the match state
    constexpr uint32_t kTeamCount = 912;               // s32 in a team record
    constexpr uint32_t kTeamLeadPlayer = 20;           // s32 player index in a team record
    constexpr uint32_t kRecordSideWords = 16;          // s32 per side in the match record
    constexpr uint32_t kPlayerSideRecord = 0xD00;      // u32 in a player record: its team-side record
    constexpr uint32_t kSideFlagOffset = 15;           // s8 in a player's team-side record
    constexpr int8_t kSlotStateWanted = 37;
    constexpr int32_t kClockStart = 900, kClockLate = 1800;
    constexpr float kPercent = 100.0f;
    constexpr int32_t kShareLow = 50, kShareHigh = 60, kShareStrong = 55;
    constexpr int32_t kShareWeight = 120, kLeadWeight = 600, kLeadCap = 3;
    constexpr int32_t kEventCode = 19, kEventFrames = 30, kSideWordStep = 5;

    game::SavedMacl macl;    // pushed on entry, popped on exit
    GuestFrame frame(36);    // r9..r13, pr, macl and two local words
    const MatchContext match(context);
    const int8_t current = MatchRecord(context).current_slot();
    const int8_t other = static_cast<int8_t>(1 - current);
    if (call_game<int32_t>(kClearToScore) == 1) return;
    const MatchRecord record(context);
    if (record.mode() != 0) return;
    if (!(load<int32_t>(match.match_state() + kClock) > kClockStart)) return;
    if (record.slot(static_cast<uint32_t>(other)).state() != kSlotStateWanted) return;
    if (load<int32_t>(kSideFlags + 4 * other) != 1) return;

    const float own = static_cast<float>(load<int32_t>(match.team(static_cast<uint32_t>(current)) + kTeamCount));
    const float opponent = static_cast<float>(load<int32_t>(match.team(static_cast<uint32_t>(other)) + kTeamCount));
    const int32_t share = static_cast<int32_t>(op_ftrc(own * kPercent / ((own + opponent) + 1.0f)));
    const int32_t clamped = share >= kShareLow ? (share > kShareHigh ? kShareHigh : share) : kShareLow;
    store<int32_t>(frame[4], clamped - kShareLow);
    store<uint32_t>(frame[0], record.address());
    const int32_t lead = static_cast<int32_t>(record.slot(static_cast<uint32_t>(current)).counter()) -
                         static_cast<int32_t>(record.slot(static_cast<uint32_t>(other)).counter());
    const uint8_t entry = static_cast<uint8_t>(call_game<uint32_t>(kPickEntry));
    const int32_t half_entry = load<int32_t>(kEntryTable + 4 * entry) / 2;    // the original rounds toward zero
    const int32_t capped_lead = lead >= 0 ? (lead > kLeadCap ? kLeadCap : lead) : 0;
    const uint32_t threshold = static_cast<uint32_t>(half_entry) +
                               static_cast<uint32_t>(load<int32_t>(frame[4])) * kShareWeight +
                               static_cast<uint32_t>(capped_lead) * kLeadWeight;
    if (lead < 0) return;
    if (!(static_cast<int32_t>(threshold) > load<int32_t>(match.match_state() + kClock))) return;

    store<int32_t>(kPreviousEvent, load<int32_t>(kEvent));
    store<int32_t>(kEvent, kEventCode);
    store<int32_t>(kEventTimer, kEventFrames);
    const uint32_t side_word = load<uint32_t>(context.address + 12) + kRecordSideWords + 4 * other;
    store<int32_t>(side_word, load<int32_t>(side_word) + kSideWordStep);
    if (lead >= 1 || share >= kShareStrong) {
        const uint32_t team = match.team(static_cast<uint32_t>(other));
        const uint32_t player = match.player(load<uint32_t>(team + kTeamLeadPlayer));
        const uint32_t side_record = load<uint32_t>(player + kPlayerSideRecord);
        if (load<int8_t>(side_record + kSideFlagOffset) == 0) store<int32_t>(kSideMarks + 4 * other, 1);
    }
    if (lead >= kLeadCap || !(load<int32_t>(match.match_state() + kClock) >= kClockLate)) store<int32_t>(kLateMark, 1);
}


// match_update_side_balances: per-frame update of the match record's two per-side words at
// +16 (a balance) and +24 (a step 0..5), each side seen against the other.
// For each side whose opponent's team word +120 is set: while the opponent's
// step is below 5 and the time left before the 0C17B620 entry chosen by
// match_phase_stat_code (that entry minus the match clock) is under the step's limit
// in row 0C1353E8 (76 bytes per entry index) but above that row's first limit
// minus 600 - or once the step is exactly 5 - the opponent's balance grows by
// half of (side's goals - opponent's goals) * (step + 1), and its step by one
// while below 5. Then, when a goal side is recorded in the world (low byte of
// +14752, -2 for none), the opponent's balance loses the scorer's goals if
// the opponent scored, and otherwise grows by 6 (while the side leads -
// compared as the original does, unsigned on sign-extended counters - and
// the clock is under 1200) or by the scorer's goals.
void update_side_balances(ContextPointer context) {
    constexpr uint32_t kPickEntry = 0x0C113164;     // match_phase_stat_code() -> u8 index
    constexpr uint32_t kEntryTable = 0x0C17B620;    // s32 per index
    constexpr uint32_t kLimitRows = 0x0C1353E8;     // s32 limits per step, one row per index
    constexpr uint32_t kLimitRowSize = 76;
    constexpr uint32_t kWorldGoalSide = 14752;      // world record (controller +4)
    constexpr uint32_t kTeamActive = 120;           // s32 in a team record
    constexpr uint32_t kBalance = 16, kStep = 24;   // s32 per side in the match record
    constexpr uint32_t kGoals = 14;                 // u8 in a slot record (its counter)
    constexpr uint32_t kClock = 48;                 // s32 in the match state
    constexpr int32_t kLastStep = 5, kWindow = -600, kLeadBonus = 6, kLeadClock = 1200;
    constexpr int8_t kNoGoal = -2;
    constexpr uint32_t kSides = 2;

    game::SavedMacl macl;    // pushed on entry, popped on exit
    GuestFrame frame(36);    // r8..r13, pr, macl and one local word
    const MatchContext match(context);
    const auto record = [&]() { return load<uint32_t>(context.address + 12); };
    const auto clock = [&]() { return load<int32_t>(match.match_state() + kClock); };
    const auto goals = [&](uint32_t slot) { return load<uint8_t>(MatchRecord(context).slot_at(slot) + kGoals); };
    const auto add_to = [](uint32_t address, uint32_t amount) {
        store<uint32_t>(address, load<uint32_t>(address) + amount);
    };

    for (uint32_t side = 0; side < kSides; ++side) {
        const uint32_t other = (side + 1) & 1;
        const uint32_t pick = call_game<uint32_t>(kPickEntry) & 0xFF;
        const int32_t entry = load<int32_t>(kEntryTable + 4 * pick);
        const uint32_t world = load<uint32_t>(context.address + 4);
        const int8_t goal_side = static_cast<int8_t>(load<uint32_t>(world + kWorldGoalSide));
        if (load<int32_t>(match.team(other) + kTeamActive) == 0) continue;

        const int32_t step = load<int32_t>(record() + kStep + 4 * other);
        bool advance = step == kLastStep;
        if (!advance && !(step >= kLastStep)) {
            const uint32_t row = kLimitRows + kLimitRowSize * pick;
            const auto remaining = [&]() {
                return static_cast<int32_t>(static_cast<uint32_t>(entry) - static_cast<uint32_t>(clock()));
            };
            if (!(remaining() >= load<int32_t>(row + 4 * static_cast<uint32_t>(step)))) {
                const int32_t remaining_again = remaining();
                const int32_t floor = static_cast<int32_t>(load<uint32_t>(row) + static_cast<uint32_t>(kWindow));
                advance = remaining_again > floor;
            }
        }
        if (advance) {
            const int32_t lead = static_cast<int32_t>(goals(side)) - static_cast<int32_t>(goals(other));
            const uint32_t weight = load<uint32_t>(record() + kStep + 4 * other) + 1;
            const int32_t weighted = static_cast<int32_t>(static_cast<uint32_t>(lead) * weight);
            add_to(record() + kBalance + 4 * other, static_cast<uint32_t>(weighted / 2));    // rounds toward zero
            if (!(load<int32_t>(record() + kStep + 4 * other) >= kLastStep)) add_to(record() + kStep + 4 * other, 1);
        }

        if (goal_side == kNoGoal) continue;
        const uint32_t scorer = static_cast<uint32_t>(static_cast<int32_t>(goal_side));
        if (goal_side == static_cast<int8_t>(other)) {
            const uint32_t balance = record() + kBalance + 4 * other;
            store<uint32_t>(balance, load<uint32_t>(balance) - goals(scorer));
            continue;
        }
        store<uint32_t>(frame[0], record());
        const uint32_t own_goals = static_cast<uint32_t>(load<int8_t>(MatchRecord(context).slot_at(side) + kGoals));
        const uint32_t other_goals = static_cast<uint32_t>(load<int8_t>(MatchRecord(context).slot_at(other) + kGoals));
        if (own_goals > other_goals && !(clock() >= kLeadClock)) {
            add_to(record() + kBalance + 4 * other, kLeadBonus);
        } else {
            add_to(record() + kBalance + 4 * other, goals(scorer));
        }
    }
}

// match_check_play_situation: a yes/no check of the play situation (what it decides in the game is not established). It answers
// no straight away while the event word 0C2E4720 is 10, the s16 at 0C2E46BC is positive, or the controller's +0x10
// record has 1 at +0 or anything but -2 at +0x18. Then, in match mode 2 with the world word +0x3C84 at least 10,
// and unless the linked record (+0xD00) of the player the +0x08 record names at +0x50 has a zero word +8 and a
// float +0x94 not above 3:
// * with the +0x18 record's byte +0x0A, the +0x08 record's word +0x98 and the world word +0x38BC all zero, the
//   answer is player_check_no_blocking_holder;
// * otherwise yes when the +0x08 record's word +0x48 is above 300; else, while |world float +0x395C| < 26.25, both
//   player_check_no_blocking_holder and player_keep_current_target must hold; else the ball (world +0x3898) must be
//   slower than 2.7777774 (+20) with sin(heading +6) * that speed on the side opposite to the sign of +0x395C, and
//   player_keep_current_target and then player_check_no_blocking_holder must hold.
// Every other outcome falls back to: yes when the word 0C2E4728 is 10 and the event word is 3, 4, 5 or 6.
int32_t check_play_situation(ContextPointer context) {
    constexpr uint32_t kNoBlockingHolder = 0x0C0C8014;    // player_check_no_blocking_holder() -> 1
    constexpr uint32_t kKeepTarget = 0x0C0C8084;          // player_keep_current_target() -> 1
    constexpr uint32_t kEvent = 0x0C2E4720;               // u32
    constexpr uint32_t kEventGate = 0x0C2E4728;           // u32
    constexpr uint32_t kCountdown = 0x0C2E46BC;           // s16
    constexpr uint32_t kRecord08 = 0x08, kRecord10 = 0x10, kRecord18 = 0x18;
    constexpr uint32_t kPlayerIndex = 0x50, kWord48 = 0x48, kWord98 = 0x98;
    constexpr uint32_t kRecord10Word0 = 0x00, kRecord10Word18 = 0x18, kRecord18Byte = 0x0A;
    constexpr uint32_t kLinkedRecord = 0xD00, kLinkedWord = 0x08, kLinkedFloat = 0x94;
    constexpr uint32_t kMatchMode = 0x10;
    constexpr uint32_t kWorldCount = 0x3C84, kWorldWord = 0x38BC, kWorldLeadX = 0x395C, kWorldBall = 0x3898;
    constexpr uint32_t kBallSpeed = 20, kBallHeading = 6;
    constexpr int32_t kEventBlocked = 10, kRecord10Blocked = 1, kNone = -2, kMatchModeChecked = 2;
    constexpr int32_t kWorldCountMinimum = 10, kWord48Limit = 300, kGateOpen = 10;
    constexpr float kLinkedFloatLimit = 3.0f, kLeadLimit = 26.25f;
    constexpr float kSlowBall = 0x1.638e36p+1f;          // 2.7777774 (0x4031C71B)
    // Saved fr15, pr and 24 bytes of locals.
    GuestFrame frame(32);
    const MatchContext controller(context);
    const auto world = [&] { return load<uint32_t>(context.address + kWorldPointer); };
    const auto record08 = [&] { return load<uint32_t>(context.address + kRecord08); };
    const auto record10 = [&] { return load<uint32_t>(context.address + kRecord10); };
    const auto yes = [&](uint32_t check) { return call_game<int32_t>(check) == 1; };

    const uint32_t player = controller.player(load<uint32_t>(record08() + kPlayerIndex));
    const uint32_t linked = load<uint32_t>(player + kLinkedRecord);
    if (load<int32_t>(kEvent) == kEventBlocked) return 0;
    if (load<int16_t>(kCountdown) > 0) return 0;
    if (load<int32_t>(record10() + kRecord10Word0) == kRecord10Blocked) return 0;
    if (load<int32_t>(record10() + kRecord10Word18) != kNone) return 0;

    const auto decide = [&]() -> bool {
        if (load<int16_t>(controller.match_state() + kMatchMode) != kMatchModeChecked) return false;
        if (!(load<int32_t>(world() + kWorldCount) >= kWorldCountMinimum)) return false;
        if (load<uint32_t>(linked + kLinkedWord) == 0 && !(load<float>(linked + kLinkedFloat) > kLinkedFloatLimit)) {
            return false;
        }
        if (load<int8_t>(load<uint32_t>(context.address + kRecord18) + kRecord18Byte) == 0 &&
            load<uint32_t>(record08() + kWord98) == 0 && load<uint32_t>(world() + kWorldWord) == 0) {
            return yes(kNoBlockingHolder);
        }
        if (load<int32_t>(record08() + kWord48) > kWord48Limit) return true;
        if (kLeadLimit > std::fabs(load<float>(world() + kWorldLeadX))) {
            return yes(kNoBlockingHolder) && yes(kKeepTarget);
        }
        if (!(kSlowBall > load<float>(load<uint32_t>(world() + kWorldBall) + kBallSpeed))) return false;
        const bool leadNegative = 0.0f > load<float>(world() + kWorldLeadX);
        const uint32_t ball = load<uint32_t>(world() + kWorldBall);
        const float speed = load<float>(ball + kBallSpeed);
        const uint32_t heading = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ball + kBallHeading)));
        const float across = math::fsca_sin_cos(heading).sin * speed;
        if (leadNegative ? !(across > 0.0f) : !(0.0f > across)) return false;
        return yes(kKeepTarget) && yes(kNoBlockingHolder);
    };
    if (decide()) return 1;
    if (load<int32_t>(kEventGate) != kGateOpen) return 0;
    const int32_t event = load<int32_t>(kEvent);
    return event == 3 || event == 4 || event == 5 || event == 6 ? 1 : 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C093D24, match_check_pos_cond, game::match::match_check_pos_cond)
VS2_GAME_FUNCTION(0x0C094EC4, match_mode_transition, game::match::mode_transition)
VS2_GAME_FUNCTION(0x0C0BE3C0, match_read_side_values, game::match::read_side_values)
VS2_GAME_FUNCTION(0x0C076E1E, stat_record_kind_count, game::match::stat_record_kind_count)
VS2_GAME_FUNCTION(0x0C0BB2B8, match_counter_reset_check, game::match::counter_reset_check)
VS2_GAME_FUNCTION(0x0C0BEE80, match_late_lead_check, game::match::late_lead_check)
VS2_GAME_FUNCTION(0x0C0ACBC0, match_update_side_balances, game::match::update_side_balances)
VS2_GAME_FUNCTION(0x0C0C7E40, match_check_play_situation, game::match::check_play_situation)
