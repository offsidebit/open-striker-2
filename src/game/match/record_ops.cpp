// Small operations on the match record (the controller's +0x0C, see
// match_record.h): its initial state, the side pair chosen for a value, two
// per-slot ratios, an "is the active side ready" test and a random timer.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kGetSlotState = 0x0C0AC750;     // match_get_slot_state(side)
constexpr uint32_t kSlotFlagBit0 = 0x0C0ABB30;     // player_get_flag_bit0(slot)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;        // rand_float_abs()
constexpr uint32_t kInitTeamSlots = 0x0C0ABC1E;    // match_init_both_slot_records()

constexpr int8_t kNoSide = -2;                     // slot state / slot index meaning "none"

// Header fields of the match record beyond the view in match_record.h.
constexpr uint32_t kWord0 = 0x00, kWord4 = 0x04;
constexpr uint32_t kMode = 0x08, kByte9 = 0x09, kSlotA = 0x0A, kByte11 = 0x0B, kSlotB = 0x0C, kByte13 = 0x0D;
constexpr uint32_t kPairWords = 0x10;              // two u32 at +0x10 and two at +0x18
constexpr uint32_t kByte32 = 0x20, kByte33 = 0x21, kTimer = 0x22, kTimerLimit = 0x23;
constexpr uint32_t kSlotCount = 0x04;              // s16 of a slot record
constexpr uint32_t kSlotFree = 0x18;               // u8 of a slot record, zero while the side is free

// sum = the record's byte +11 plus the slot's count; the slot's value over
// that sum (at least 1, judged by its low byte), as the game divides.
float slot_ratio(ContextPointer context, uint32_t slotIndex, uint32_t valueOffset) {
    const MatchRecord record(context);
    const uint32_t slot = record.slot_at(slotIndex & 0xFF);
    const int32_t sum = load<int8_t>(record.address() + kByte11) + load<int16_t>(slot + kSlotCount);
    const uint32_t divisor = static_cast<uint8_t>(sum) >= 1 ? static_cast<uint8_t>(sum) : 1;
    const int32_t value = load<uint8_t>(slot + valueOffset);
    return static_cast<float>(game_div(value, static_cast<int32_t>(divisor)));
}

// The original source's clamp, inlined: with lo <= hi it is the usual clamp;
// the other order (never used with these constants) is kept as compiled.
int32_t clamp_value(int32_t value, int32_t lo, int32_t hi) {
    if (hi >= lo) {
        if (value < lo) return lo;
        if (hi < value) return hi;
        return value;
    }
    if (hi > value) return hi;
    if (value > lo) return lo;
    return value;
}

}  // namespace

// match_init_state_block: resets the record's header (mode 2, no slots
// chosen, the pair words and the timer cleared, timer limit 255) and
// initialises both team slots.
void init_state_block(ContextPointer context) {
    constexpr int8_t kInitialMode = 2;
    constexpr uint8_t kNoLimit = 255;
    const auto record = [&] { return MatchRecord(context).address(); };
    store<uint32_t>(record() + kWord4, 0);
    store<uint32_t>(record() + kWord0, 0);
    store<int8_t>(record() + kMode, kInitialMode);
    store<int8_t>(record() + kByte9, 0);
    store<int8_t>(record() + kSlotA, kNoSide);
    store<int8_t>(record() + kByte11, 0);
    store<int8_t>(record() + kSlotB, kNoSide);
    store<int8_t>(record() + kByte13, 0);
    for (uint32_t offset = 0; offset < 8; offset += 4) {
        store<uint32_t>(record() + kPairWords + offset, 0);
        store<uint32_t>(record() + kPairWords + 8 + offset, 0);
    }
    store<int8_t>(record() + kByte32, 0);
    store<int8_t>(record() + kByte33, kInitialMode);
    store<int8_t>(record() + kTimer, 0);
    store<uint8_t>(record() + kTimerLimit, kNoLimit);
    tail_call_game(kInitTeamSlots);
}

// match_side_pair: writes the pair (first, second) for `value`. When both sides
// are taken it asks both for their state: neither has one -> (value,
// value ^ 1); only the second has one -> (1, 0); the first has one ->
// (0, 1). Otherwise the pair is (1, 0) when the second side is taken and
// (0, 1) when it is free.
void side_pair(ContextPointer context, uint32_t value, uint32_t firstOut, uint32_t secondOut) {
    GuestFrame frame(28);    // r13, r12, r11, pr and 12 bytes of locals
    const auto taken = [&](uint32_t side) { return load<int8_t>(MatchRecord(context).slot_at(side) + kSlotFree) != 0; };
    const auto write = [&](uint32_t first, uint32_t second) {
        store<uint32_t>(firstOut, first);
        store<uint32_t>(secondOut, second);
    };
    if (taken(0) && taken(1)) {
        const int8_t first = static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, 0));
        const int8_t second = static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, 1));
        if (first != kNoSide) {
            write(0, 1);
        } else if (second == kNoSide) {
            write(value, 1 ^ value);
        } else {
            write(1, 0);
        }
        return;
    }
    if (taken(1)) {
        write(1, 0);
    } else {
        write(0, 1);
    }
}

// match_slot_ratio_16 / match_slot_ratio_17: the slot's byte +16 (or +17) over its share
// sum (see slot_ratio), as a float.
float slot_ratio_16(ContextPointer context, uint32_t slotIndex) { return slot_ratio(context, slotIndex, 0x10); }
float slot_ratio_17(ContextPointer context, uint32_t slotIndex) { return slot_ratio(context, slotIndex, 0x11); }

// match_active_side_ready: in mode 0, whether the current slot (+0x0A) has flag bit 0
// set; in mode 1, whether slots 0 and 1 both have it; 0 in other modes.
int32_t active_side_ready(ContextPointer context) {
    GuestFrame frame(4);    // pr
    const auto flag = [](int32_t slot) { return static_cast<uint8_t>(call_game<uint32_t>(kSlotFlagBit0, slot)) != 0; };
    switch (load<uint8_t>(MatchRecord(context).address() + kMode)) {
        case 0: return flag(load<int8_t>(MatchRecord(context).address() + kSlotA)) ? 1 : 0;
        case 1:
            if (!flag(0)) return 0;
            return flag(1) ? 1 : 0;
        default: return 0;
    }
}

// match_randomize_timer: a random timer of 0..30 frames (+0x22) with the limit at
// +0x23 lifted to 255. The original first searches the 32 u16 at
// 0C2DB4B4 + 200 for their minimum and then ignores it; that search only
// reads memory, so it is left out.
void randomize_timer(ContextPointer context) {
    constexpr float kRange = 31.0f;
    constexpr uint8_t kNoLimit = 255;
    GuestFrame frame(4);    // pr
    const float random = call_game<float>(kRandomAbs);
    store<uint8_t>(MatchRecord(context).address() + kTimer, static_cast<uint8_t>(op_ftrc(random * kRange)));
    store<uint8_t>(MatchRecord(context).address() + kTimerLimit, kNoLimit);
}

// match_update_side_rating: updates the rating of `side` (u32 at +0x10 + 4 * side of the
// match record) and its step counter (+0x18 + 4 * side). The inputs are the
// side's share of the two teams' scores (+912 of the team records, as a
// percentage of their sum + 1), the difference of the teams' bytes +124 and
// of the sides' slot bytes +14, the current phase code (match_phase_stat_code) and
// the match timers at +48 / +56 of the match state (which only count every
// 720 frames). In the record's kind 2 the first update adds 5 and then the
// timer updates add the clamped (-3..3) balance - 45; otherwise the first
// five steps follow a schedule table, adding the clamped balance - 50 and the
// step, and later steps add the clamped full balance - 48 and snap the
// rating to 23, 15 or 7 once it leaves -14..43. What the rating drives is not
// established.
void update_side_rating(ContextPointer context, uint32_t sideArgument) {
    constexpr uint32_t kPhaseCode = 0x0C113164;        // match_phase_stat_code(): the current phase code
    constexpr uint32_t kCodeTable = 0x0C17B620;        // one s32 per phase code
    constexpr uint32_t kSchedule = 0x0C1353E8;         // 76 bytes per phase code: s32 per step
    constexpr uint32_t kScheduleStride = 76;
    constexpr uint32_t kTeamScore = 912, kTeamByte = 124, kSlotByte = 14;
    constexpr uint32_t kRating = 0x10, kRatingStep = 0x18, kKind = 0x09;
    constexpr uint32_t kTimerA = 48, kTimerB = 56;     // s32 of the match state
    constexpr int32_t kTimerPeriod = 720;
    constexpr uint8_t kKindSteady = 2;
    constexpr int32_t kFirstBonus = 5, kSteadyStep = 6, kScheduleSteps = 5;
    constexpr int32_t kStep = 3;
    constexpr float kPercent = 100.0f;
    const SavedMacl savedMacl;    // the original saves and restores MACL around its multiply
    GuestFrame frame(44);         // r13, r12, r11, r10, r8, pr, macl and 16 bytes of locals

    const int8_t side = static_cast<int8_t>(sideArgument);
    const int32_t code = call_game<int32_t>(kPhaseCode);
    const int32_t codeValue = load<int32_t>(kCodeTable + 4u * static_cast<uint8_t>(code));
    const int8_t other = static_cast<int8_t>((side + 1) & 1);
    const auto team = [&](int32_t index) {
        return load<uint32_t>(context.address + 0x4C + static_cast<uint32_t>(index * 4));
    };
    const uint32_t otherTeam = team(other), ownTeam = team(side);
    const float otherScore = static_cast<float>(load<int32_t>(otherTeam + kTeamScore));
    const float ownScore = static_cast<float>(load<int32_t>(ownTeam + kTeamScore));
    const float share = ownScore * kPercent / (otherScore + ownScore + 1.0f);
    const int32_t byteLead = load<int8_t>(otherTeam + kTeamByte) - load<int8_t>(ownTeam + kTeamByte);
    const MatchRecord record(context);
    const auto slotByte = [&](int32_t index) {
        const uint32_t slot = record.address() + 0x24 + static_cast<uint32_t>(index * 0x24);
        return static_cast<int32_t>(load<uint8_t>(slot + kSlotByte));
    };
    const int32_t slotLead = slotByte(other) - slotByte(side);
    const int32_t percent = static_cast<int32_t>(op_ftrc(share));
    const int32_t balance = percent + byteLead;

    const auto field = [&](uint32_t offset) {
        return MatchRecord(context).address() + offset + static_cast<uint32_t>(side * 4);
    };
    const auto add_rating = [&](int32_t value) {
        store<int32_t>(field(kRating), load<int32_t>(field(kRating)) + value);
    };
    const uint32_t state = load<uint32_t>(context.address + 0x34);
    const auto on_period = [](int32_t timer) { return timer > kTimerPeriod && game_mod(timer, kTimerPeriod) == 0; };

    if (load<uint8_t>(record.address() + kKind) == kKindSteady) {
        if (load<int32_t>(field(kRatingStep)) != kSteadyStep) {
            add_rating(kFirstBonus);
            store<int32_t>(field(kRatingStep), kSteadyStep);
            return;
        }
        if (!on_period(load<int32_t>(load<uint32_t>(context.address + 0x34) + kTimerB))) return;
        add_rating(clamp_value(balance - 45, -kStep, kStep));
        return;
    }

    const int32_t step = load<int32_t>(field(kRatingStep));
    if (step < kScheduleSteps) {
        const uint32_t row = kSchedule + multiply_u16(kScheduleStride, static_cast<uint8_t>(code));
        if (load<int32_t>(row + 4u * static_cast<uint32_t>(step)) ==
            static_cast<int32_t>(static_cast<uint32_t>(codeValue) - load<uint32_t>(state + kTimerA))) {
            if (load<int32_t>(field(kRatingStep)) > 0) add_rating(clamp_value(balance - 50, -kStep, kStep));
            add_rating(clamp_value(load<int32_t>(field(kRatingStep)) + 1, 0, kScheduleSteps));
            store<int32_t>(field(kRatingStep), load<int32_t>(field(kRatingStep)) + 1);
            return;
        }
    }
    if (load<int32_t>(field(kRatingStep)) != kScheduleSteps) return;
    if (!on_period(load<int32_t>(load<uint32_t>(context.address + 0x34) + kTimerA))) return;
    add_rating(clamp_value(2 * slotLead + percent + byteLead - 48, -kStep, kStep));
    constexpr int32_t kHigh = 44, kLow = -14;
    if (load<int32_t>(field(kRating)) >= kHigh) {
        store<int32_t>(field(kRating), slotLead > 0 ? 23 : 15);
    } else if (!(load<int32_t>(field(kRating)) > kLow)) {
        store<int32_t>(field(kRating), slotLead >= 0 ? 15 : 7);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0ABC8A, match_init_state_block, game::match::init_state_block)
VS2_GAME_FUNCTION(0x0C0ABBA0, match_side_pair, game::match::side_pair)
VS2_GAME_FUNCTION(0x0C0AD268, match_slot_ratio_16, game::match::slot_ratio_16)
VS2_GAME_FUNCTION(0x0C0AD2AE, match_slot_ratio_17, game::match::slot_ratio_17)
VS2_GAME_FUNCTION(0x0C0AD388, match_active_side_ready, game::match::active_side_ready)
VS2_GAME_FUNCTION(0x0C0AD42A, match_randomize_timer, game::match::randomize_timer)
VS2_GAME_FUNCTION(0x0C0AC908, match_update_side_rating, game::match::update_side_rating)
