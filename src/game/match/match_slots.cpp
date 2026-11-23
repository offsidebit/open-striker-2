// Functions that work on the match controller's slot records and statistics:
// the two sides' counters and state codes, the hold flag, the per-side
// statistics bytes and a few predicates over them.
//
// All of them take the controller through the "current object" register (see
// match_record.h) and so are bound with a ContextPointer parameter.
#include <cstdint>
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSideCount = 2;

}  // namespace

// match_inc_team_counter: bumps the counter of side 0 (team argument zero) or
// side 1, which stops at 99.
void inc_team_counter(ContextPointer context, uint32_t team) {
    constexpr uint32_t kCounterCap = 99;
    const SlotRecord slot = MatchRecord(context).slot((team & 0xFF) == 0 ? 0 : 1);
    if (slot.counter() >= kCounterCap) return;
    store<uint8_t>(slot.address() + SlotRecord::kCounter, static_cast<uint8_t>(slot.counter() + 1));
}

// match_set_slot_value: stores a value in the state byte of slot 0..2 and
// returns 1; an index above 2 or a value of 38 and more (signed byte) is
// refused with 0.
int32_t set_slot_value(ContextPointer context, uint32_t index, uint32_t value) {
    constexpr uint32_t kLastSlot = 2;
    constexpr int32_t kValueLimit = 38;
    if ((index & 0xFF) > kLastSlot) return 0;
    if (static_cast<int8_t>(value) >= kValueLimit) return 0;
    const SlotRecord slot = MatchRecord(context).slot(index & 0xFF);
    store<uint8_t>(slot.address() + 8, static_cast<uint8_t>(value));
    return 1;
}

// match_get_slot_state: the second state code of `slot`. For the active slot
// it is the other side's code that decides: 4, or 7 when the other side
// already is in state 4.
int32_t get_slot_state(ContextPointer context, uint32_t slotIndex) {
    constexpr int32_t kOtherPending = 4, kBothPending = 7;
    const MatchRecord record(context);
    const uint32_t slot = slotIndex & 0xFF;
    if (record.active_slot() == slot) {
        return record.slot(slot ^ 1).state_2() == kOtherPending ? kBothPending : kOtherPending;
    }
    return record.slot(slot).state_2();
}

// goal_is_clear_to_score: 1 when the byte at +0x18 of both sides is zero.
int32_t goal_is_clear_to_score(ContextPointer context) {
    const MatchRecord record(context);
    return record.slot(0).byte_18() == 0 && record.slot(1).byte_18() == 0;
}

// match_clamp_slot_index: while the mode byte is zero, derives the stored index (0..4)
// from the team byte and a statistics byte at 0C2DB4C7, which is first
// clamped to a step of at most 3. Returns the stored index, or the mode byte
// when that is not zero.
int32_t clamp_slot_index(ContextPointer context) {
    constexpr uint32_t kStatisticsByte = 0x0C2DB4C7;
    constexpr int32_t kMaxStep = 3, kMaxIndex = 4;
    const MatchRecord record(context);
    const int32_t mode = record.mode();
    if (mode != 0) return mode;
    int32_t step = static_cast<int32_t>(load<uint8_t>(kStatisticsByte)) - 1;
    if (step < -1)
        step = -1;
    else if (step > kMaxStep)
        step = kMaxStep;
    int32_t index = record.team() + step + 1;
    if (index < 0)
        index = 0;
    else if (index > kMaxIndex)
        index = kMaxIndex;
    store<uint8_t>(record.address() + MatchRecord::kStoredIndex, static_cast<uint8_t>(index));
    return index;
}

// match_swap_team_leader: points the lead flag at the side whose counter is one ahead
// of the other's (0 when side 0 leads by one, 1 when side 1 does).
void swap_team_leader(ContextPointer context) {
    const MatchRecord record(context);
    const int32_t first = record.slot(0).counter(), second = record.slot(1).counter();
    if (first - 1 == second) {
        store<uint8_t>(record.address() + MatchRecord::kLeadFlag, 0);
    } else if (second - 1 == first) {
        store<uint8_t>(record.address() + MatchRecord::kLeadFlag, 1);
    }
}

// match_set_slot_field_36: stores a byte in a slot's +0x12, a negative value becoming 0.
void set_slot_field_36(ContextPointer context, uint32_t index, uint32_t value) {
    const SlotRecord slot = MatchRecord(context).slot(index & 0xFF);
    const uint8_t stored = static_cast<int8_t>(value) < 0 ? 0 : static_cast<uint8_t>(value);
    store<uint8_t>(slot.address() + SlotRecord::kByte12, stored);
}

// match_slot_flag_check: tests bit 0 of the flag word of the current slot (mode 0), or
// of both sides' flag words (mode 1); any other mode gives 0.
int32_t slot_flag_check(ContextPointer context) {
    constexpr uint32_t kBit = 1;
    const MatchRecord record(context);
    const uint8_t mode = static_cast<uint8_t>(record.mode());
    if (mode == 0) {
        const uint32_t current = static_cast<uint32_t>(static_cast<int32_t>(record.current_slot()));
        return (record.slot(current).flags() & kBit) != 0;
    }
    if (mode == 1) {
        return (record.slot(0).flags() & kBit) != 0 && (record.slot(1).flags() & kBit) != 0;
    }
    return 0;
}

// match_slot_is_hold: decides whether slot `index` is "held" and stores the answer
// (0 or 1) in the slot's word at +0x20. Only a slot in state 18 can be held;
// it is held when it is the current slot, when the other slot is in state 12,
// when the mode byte is 1, or when a word of the structure behind the pointer
// at 0C2E4B74 (+164) is not zero.
void slot_is_hold(ContextPointer context, uint32_t index) {
    constexpr int32_t kStateHoldable = 18, kStateOtherHolding = 12;
    constexpr uint32_t kStructurePointer = 0x0C2E4B74;
    constexpr uint32_t kStructureWord = 164;
    const MatchRecord record(context);
    const uint32_t slotIndex = index & 0xFF;
    uint32_t hold = 0;
    if (record.slot(slotIndex).state() == kStateHoldable) {
        hold = 1;
        const bool isCurrent = static_cast<int32_t>(slotIndex) == record.current_slot();
        if (!isCurrent && record.slot(slotIndex ^ 1).state() != kStateOtherHolding &&
            static_cast<uint8_t>(record.mode()) != 1) {
            hold = load<uint32_t>(load<uint32_t>(kStructurePointer) + kStructureWord) != 0 ? 1 : 0;
        }
    }
    store<uint32_t>(record.slot(slotIndex).address() + SlotRecord::kHold, hold);
}

// match_slot_can_act: 1 when slot `index` is in a state that allows it to act. Some
// states always do (2, 19, 36, 37), some while the byte at +7 is zero (4, 8,
// 11, 16, 33) and state 21 while it is 1.
int32_t slot_can_act(ContextPointer context, uint32_t index) {
    const SlotRecord slot = MatchRecord(context).slot(index & 0xFF);
    switch (slot.state()) {
        case 2:
        case 37:
        case 19:
        case 36: return 1;
        case 8:
        case 4:
        case 16:
        case 11:
        case 33: return slot.flag_7() == 0;
        case 21: return slot.flag_7() == 1;
        default: return 0;
    }
}

// match_sides_state_pair: 1 when the two sides' state codes form one of the pairs that
// go together (in either order): 0/16, 23/12, 6/13, 2/3 and 19/5.
int32_t sides_state_pair(ContextPointer context) {
    const MatchRecord record(context);
    const int32_t first = record.slot(0).state(), second = record.slot(1).state();
    const auto pair = [&](int32_t a, int32_t b) { return (first == a && second == b) || (first == b && second == a); };
    return pair(0, 16) || pair(23, 12) || pair(6, 13) || pair(2, 3) || pair(19, 5);
}

// match_update_slot_offsets: for each side, rates the other side against it (a float table
// indexed by state code; the difference is the other's rating minus its own)
// and sets the other side's word at +0x10 of the match record: a byte from a
// table indexed by the other side's state, lowered by 1 when the difference
// is above 0.5 and raised by 1 or by 2 when it is below -0.25 or -0.5. The
// word at +0x18 is cleared on the way. A side in state 37 gains 2 more while
// its entry of the table at 0C2C023C is 0. Sides whose byte at +0x18 is 1
// are skipped.
void update_slot_offsets(ContextPointer context) {
    constexpr uint32_t kRatings = 0x0C17B228;          // float per state code
    constexpr uint32_t kOffsetByState = 0x0C13598C;    // signed byte per state code
    constexpr uint32_t kBlockedWords = 0x0C2C023C;     // word per side
    constexpr float kDiffHigh = 0.5f, kDiffLow = -0.25f, kDiffLower = -0.5f;
    constexpr int32_t kStateSpecial = 37;
    constexpr uint8_t kSideSkipped = 1;
    constexpr uint32_t kOffsetWords = 0x10, kClearedWords = 0x18;

    const MatchRecord record(context);
    for (uint32_t side = 0; side < kSideCount; ++side) {
        const uint32_t other = (side + 1) & 1;
        const SlotRecord otherSlot = record.slot(other), slot = record.slot(side);
        const float difference = load<float>(kRatings + 4 * static_cast<uint32_t>(otherSlot.state())) -
                                 load<float>(kRatings + 4 * static_cast<uint32_t>(slot.state()));
        if (slot.byte_18() == kSideSkipped) continue;

        const uint32_t offsetWord = record.address() + kOffsetWords + 4 * other;
        store<int32_t>(offsetWord, load<int8_t>(kOffsetByState + static_cast<uint32_t>(otherSlot.state())));
        store<uint32_t>(record.address() + kClearedWords + 4 * other, 0);
        if (difference > kDiffHigh) {
            store<int32_t>(offsetWord, load<int32_t>(offsetWord) - 1);
        } else if (kDiffLow > difference) {
            store<int32_t>(offsetWord, load<int32_t>(offsetWord) + 1);
        } else if (kDiffLower > difference) {
            store<int32_t>(offsetWord, load<int32_t>(offsetWord) + 2);
        }
        if (otherSlot.state() == kStateSpecial && load<uint32_t>(kBlockedWords + 4 * other) == 0) {
            store<int32_t>(offsetWord, load<int32_t>(offsetWord) + 2);
        }
    }
}

// match_init_slot_record: clears the slot record `index` of the table at
// +0x47EC of the controller itself (a second, separate table of 0x24-byte
// records) and marks its four bytes at +8 as unset (0xFE).
void init_slot_record(ContextPointer context, uint32_t index) {
    constexpr uint32_t kTable = 0x47EC, kRecordSize = 0x24;
    constexpr uint8_t kUnset = 0xFE;
    const uint32_t record = context.address + kTable + kRecordSize * index;
    store<uint32_t>(record, 0);
    store<uint16_t>(record + 4, 0);
    store<uint8_t>(record + 7, 0);
    store<uint8_t>(record + 6, 0);
    for (uint32_t offset = 11; offset >= 8; --offset) store<uint8_t>(record + offset, kUnset);
    store<uint8_t>(record + 13, 0);
    store<uint8_t>(record + 12, 0);
    store<uint8_t>(record + 17, 0);
    store<uint8_t>(record + 16, 0);
    store<uint8_t>(record + 15, 0);
    store<uint8_t>(record + 14, 0);
    store<uint32_t>(record + 28, 0);
    store<uint32_t>(record + 32, 0);
    store<uint8_t>(record + 24, 0);
    store<uint32_t>(record + 20, 0);
    store<uint8_t>(record + 18, 0);
}

// match_slot_timing_check: whether slot `index` has reached the timing threshold
// `selector` of the table at 0C2DBD1C (12-byte entries). The slot's pair of
// bytes (+0x10 minus +0x11, then +0x10) and the team byte are compared with
// the entry's bytes +5, +4 and +6 in that order; the first that differs
// decides. When all are equal, an entry byte of -1 means reached, otherwise
// the entry's low nibble is compared with the byte at 0C2E6758.
int32_t slot_timing_check(ContextPointer context, uint32_t index, uint32_t selector) {
    constexpr uint32_t kThresholds = 0x0C2DBD1C;
    constexpr uint32_t kEntrySize = 12;
    constexpr uint32_t kLimitByte = 0x0C2E6758;
    const MatchRecord record(context);
    const SlotRecord slot = record.slot(index & 0xFF);
    const uint32_t entry = kThresholds + kEntrySize * (selector & 0xFF);

    const int32_t first = slot.value_16() - slot.value_17(), second = slot.value_16(), third = record.team();
    const int32_t wantFirst = load<uint8_t>(entry + 5), wantSecond = load<uint8_t>(entry + 4),
                  wantThird = load<uint8_t>(entry + 6);
    const int8_t extra = load<int8_t>(entry + 8);

    if (first < wantFirst) return 0;
    if (first > wantFirst) return 1;
    if (second > wantSecond) return 1;
    if (second < wantSecond) return 0;
    if (third > wantThird) return 1;
    if (third < wantThird) return 0;
    if (extra == -1) return 1;
    return load<uint8_t>(kLimitByte) >= (extra & 0x0F) ? 0 : 1;
}

// team_stat_set_01: sets byte +1 of the team's two statistics entries (players 0 and 1) to `first` and `second`.
void team_stat_set_01(uint32_t first, uint32_t second, ContextPointer context) {
    const uint32_t team = MatchRecord(context).team();
    store<uint8_t>(team_stat_address(team, 0) + 1, static_cast<uint8_t>(first));
    store<uint8_t>(team_stat_address(team, 1) + 1, static_cast<uint8_t>(second));
}

// team_stat_inc_02 / 03 / 04: bump byte +2, +3 or +4 of the team statistics
// entry for player `index`.
void team_stat_inc_02(ContextPointer context, uint32_t index) {
    const uint32_t entry = team_stat_address(MatchRecord(context).team(), index);
    store<uint8_t>(entry + 2, static_cast<uint8_t>(load<uint8_t>(entry + 2) + 1));
}

void team_stat_inc_03(ContextPointer context, uint32_t index) {
    const uint32_t entry = team_stat_address(MatchRecord(context).team(), index);
    store<uint8_t>(entry + 3, static_cast<uint8_t>(load<uint8_t>(entry + 3) + 1));
}

void team_stat_inc_04(ContextPointer context, uint32_t index) {
    const uint32_t entry = team_stat_address(MatchRecord(context).team(), index);
    store<uint8_t>(entry + 4, static_cast<uint8_t>(load<uint8_t>(entry + 4) + 1));
}

// team_stat_add_10: adds to the word at +0x10 of the entry, except while the
// match state's mode (s16 at +0x10) is 9.
void team_stat_add_10(ContextPointer context, uint32_t index, uint32_t amount) {
    constexpr int16_t kModeNoStats = 9;
    constexpr uint32_t kModeField = 0x10;
    if (load<int16_t>(MatchContext(context).match_state() + kModeField) == kModeNoStats) return;
    const uint32_t entry = team_stat_address(MatchRecord(context).team(), index);
    store<uint32_t>(entry + 0x10, load<uint32_t>(entry + 0x10) + amount);
}

// team_calc_possession_pct: splits 100 between the two teams from their
// counters at +0x390 of the team records; the share of team `team` goes to
// +5 of its statistics row and the remainder to +45.
void team_calc_possession_pct(ContextPointer context, uint32_t team) {
    constexpr uint32_t kCounter = 0x390;
    constexpr float kHundred = 100.0f;
    const MatchContext controller(context);
    const float first = static_cast<float>(static_cast<int32_t>(load<uint32_t>(controller.team(0) + kCounter)));
    const float second = static_cast<float>(static_cast<int32_t>(load<uint32_t>(controller.team(1) + kCounter)));
    const float sum = first + second;
    const float share = (first * kHundred) / (sum + 1.0f);
    const int32_t percent = static_cast<int32_t>(op_ftrc(share));
    const uint32_t row = team_stat_address(team, 0);
    store<uint8_t>(row + 5, static_cast<uint8_t>(percent));
    store<uint8_t>(row + 45, static_cast<uint8_t>(100 - percent));
}

// match_cache_slot_states: stores each side's second state code in byte
// +0x0B of its slot record. The original first calls match_get_slot_state
// for both sides and discards the results, then calls it again for the
// stores; the calls are kept.
void cache_slot_states(ContextPointer context) {
    constexpr uint32_t kGetSlotState = 0x0C0AC750;    // match_get_slot_state(side)
    constexpr uint32_t kCachedState = 0x0B;
    // Saved r8, pr and 12 bytes of locals.
    GuestFrame frame(20);
    call_game<int32_t>(kGetSlotState, 0u);
    call_game<int32_t>(kGetSlotState, 1u);
    const MatchRecord record(context);
    const uint32_t side0 = record.slot_at(0), side1 = record.slot_at(1);
    store<int8_t>(side0 + kCachedState, call_game<int8_t>(kGetSlotState, 0u));
    store<int8_t>(side1 + kCachedState, call_game<int8_t>(kGetSlotState, 1u));
}

// match_slot_state_allows: whether `side` may take the state code `wanted` (a byte):
// always when it already has it; otherwise by its current code: from 0 to
// 1/2/4, from 1 to 0/2/4, from 2 or 4 to 0/1, from 8 to 3, and from 3 to 8 -
// or to 7 when its slot's state byte is 9 and the other side's is none of
// 5, 10, 20, 26, 28, 30, 31. The original asks match_get_slot_state twice
// (and reads the other side's state byte in between); both calls are kept.
int32_t slot_state_allows(ContextPointer context, uint32_t side, uint32_t wanted) {
    constexpr uint32_t kGetSlotState = 0x0C0AC750;    // match_get_slot_state(side)
    GuestFrame frame(24);                             // r10..r13, pr and the saved byte
    store<uint8_t>(frame[0], static_cast<uint8_t>(wanted));
    const uint32_t code = static_cast<uint8_t>(load<int8_t>(frame[0]));
    if (static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, side)) == static_cast<int32_t>(code)) return 1;
    const uint32_t other = (side & 0xFF) ^ 1;
    const uint8_t other_state = static_cast<uint8_t>(MatchRecord(context).slot(other).state());
    const auto is = [code](std::initializer_list<uint32_t> codes) {
        for (const uint32_t c : codes) {
            if (code == c) return true;
        }
        return false;
    };
    switch (static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, side))) {
        case 0: return is({1, 4, 2});
        case 1: return is({0, 4, 2});
        case 2: return is({1, 0});
        case 3: {
            if (code == 8) return 1;
            if (code != 7) return 0;
            if (MatchRecord(context).slot(side & 0xFF).state() != 9) return 0;
            for (const uint8_t blocked : {5, 10, 26, 20, 28, 30, 31}) {
                if (other_state == blocked) return 0;
            }
            return 1;
        }
        case 4: return is({1, 0});
        case 8: return code == 3;
        default: return 0;
    }
}

// match_settle_slot_transitions: settles the transition bytes (+12, +13) of both sides' slots.
// The state table at 0C1359FE holds two s8 per state code, chosen by a slot's
// byte +7 (or +7 xor +12). Both slots' +12 are cleared; when `side`'s table
// entry equals the other side's current state code and `side` cannot act, its
// +12 and +13 are set. Then, unless the other side can act, the other side's
// +12 and +13 are set when `side`'s new entry (with its +12 applied) matches
// one of the other side's two entries but not the other, or the other's
// first entry matches `side`'s current code. The names of the codes are not
// established.
void settle_slot_transitions(ContextPointer context, uint32_t side) {
    constexpr uint32_t kGetSlotState = 0x0C0AC750;    // match_get_slot_state(side)
    constexpr uint32_t kCanAct = 0x0C0AC6E4;          // match_slot_can_act(side)
    constexpr uint32_t kStateTable = 0x0C1359FE;      // s8 pairs per state code
    constexpr uint32_t kSubState = 0x07, kStateByte = 0x08, kTransition = 0x0C, kTransitionSet = 0x0D;
    // Locals of the original frame.
    constexpr uint32_t kOtherOffset = 0, kEntry = 4, kRecord = 8, kOtherSlot = 12, kOwnEntry = 16, kOtherSide = 20;
    GuestFrame frame(52);    // r8..r13, pr and 24 bytes of locals

    const auto entry = [](uint32_t slot, int8_t column) {
        return load<int8_t>(kStateTable + 2 * static_cast<uint32_t>(load<int8_t>(slot + kStateByte)) +
                            static_cast<uint32_t>(static_cast<int32_t>(column)));
    };
    const auto slot_of = [&](uint32_t offset) { return load<uint32_t>(context.address + 12) + 0x24 + offset; };

    const int8_t own_code = static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, side));
    store<uint8_t>(frame[kOtherSide], static_cast<uint8_t>(side ^ 1));
    store<int8_t>(frame[kEntry], static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, side ^ 1)));
    const uint32_t own_offset = 0x24 * (side & 0xFF);
    const uint32_t record = load<uint32_t>(context.address + 12);
    store<uint32_t>(frame[kRecord], record);
    const uint32_t own = record + 0x24 + own_offset;
    store<int8_t>(frame[kOwnEntry], entry(own, load<int8_t>(own + kSubState)));
    store<uint32_t>(frame[kOtherOffset], 0x24 * ((side & 0xFF) ^ 1));
    const uint32_t other = record + 0x24 + load<uint32_t>(frame[kOtherOffset]);
    store<uint32_t>(frame[kOtherSlot], other);
    const int8_t other_sub = load<int8_t>(other + kSubState);
    const int8_t other_first = entry(other, other_sub);
    const int8_t other_second = entry(other, static_cast<int8_t>(other_sub ^ 1));
    store<uint8_t>(own + kTransition, 0);
    store<uint8_t>(slot_of(load<uint32_t>(frame[kOtherOffset])) + kTransition, 0);

    if (load<int8_t>(frame[kOwnEntry]) == load<int8_t>(frame[kEntry]) && call_game<int32_t>(kCanAct, side) == 0) {
        store<uint8_t>(slot_of(own_offset) + kTransition, 1);
        store<uint8_t>(slot_of(own_offset) + kTransitionSet, 1);
    }
    const uint32_t own_now = slot_of(own_offset);
    store<int8_t>(frame[kEntry], entry(own_now, static_cast<int8_t>(load<int8_t>(own_now + kTransition) ^
                                                                    load<int8_t>(own_now + kSubState))));
    const int8_t new_entry = load<int8_t>(frame[kEntry]);
    const int32_t other_side = load<int8_t>(frame[kOtherSide]);
    if (call_game<int32_t>(kCanAct, static_cast<uint32_t>(other_side)) != 0) return;
    bool mark = false;
    if (other_second != new_entry && other_first == own_code) {
        mark = true;
    } else if (other_first == new_entry && other_second != new_entry && own_code != other_second) {
        mark = true;
    }
    if (!mark) return;
    store<uint8_t>(slot_of(load<uint32_t>(frame[kOtherOffset])) + kTransition, 1);
    store<uint8_t>(slot_of(load<uint32_t>(frame[kOtherOffset])) + kTransitionSet, 1);
}

// match_begin_side_turn: starts a turn of `side`: commits the save counter of that
// kind (save_commit_block), then by the record's mode byte - 2: clears the
// record's first two words and the mode, makes `side` the current slot and
// re-initialises both team slots and the slot timer; 0: sets the mode to 1,
// re-initialises `side`'s slot record and clears the current slot's +14/+15.
// In every mode it then clears `side`'s mark in 0C2C0248, sets its slot's
// byte +24, and sets bit 0 of its slot flags (+28) only while both words of
// the meter at 0C2E6750 are zero and the side holds button 8 (its pad's half
// of the controller's held mask), clearing it otherwise; finally clears the
// side's entry of the global flag table. Returns the (possibly new) mode.
int32_t begin_side_turn(ContextPointer context, uint32_t side) {
    constexpr uint32_t kCommitBlock = 0x0C076B42;       // save_commit_block(kind)
    constexpr uint32_t kInitTeamSlots = 0x0C0ABC1E;     // match_init_both_slot_records()
    constexpr uint32_t kRandomTimer = 0x0C0AD42A;       // match_randomize_timer()
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;    // match_init_slot_record(side)
    constexpr uint32_t kClearSlotFlag = 0x0C0A496A;     // match_clear_slot_flag(side)
    constexpr uint32_t kSideMarks = 0x0C2C0248;         // s32 per side
    constexpr uint32_t kMeter = 0x0C2E6750;             // two enable words
    constexpr uint32_t kHeldButtons = 0x3C;             // controller: u32, 16 bits per pad
    constexpr uint32_t kHoldButton = 8;
    constexpr uint32_t kModeByte = 0x08, kCurrentSlot = 0x0A;
    constexpr uint32_t kSlotByte14 = 0x0E, kSlotByte15 = 0x0F, kSlotActive = 0x18;
    constexpr uint8_t kModeRestart = 2, kModeIdle = 0, kModeStarted = 1;
    GuestFrame frame(20);    // r10..r13 and pr
    call_game(kCommitBlock, side);
    const uint32_t index = side & 0xFF;
    const uint8_t mode = static_cast<uint8_t>(MatchRecord(context).mode());
    if (mode == kModeRestart) {
        const uint32_t record = MatchRecord(context).address();
        store<uint32_t>(record + 4, 0);
        store<uint32_t>(record, 0);
        store<uint8_t>(MatchRecord(context).address() + kModeByte, 0);
        store<uint8_t>(MatchRecord(context).address() + kCurrentSlot, static_cast<uint8_t>(side));
        call_game(kInitTeamSlots);
        call_game(kRandomTimer);
    } else if (mode == kModeIdle) {
        store<uint8_t>(MatchRecord(context).address() + kModeByte, kModeStarted);
        call_game(kInitSlotRecord, index);
        const MatchRecord record(context);
        const uint32_t current = record.slot_at(static_cast<uint32_t>(static_cast<int32_t>(record.current_slot())));
        store<uint8_t>(current + kSlotByte14, 0);
        store<uint8_t>(current + kSlotByte15, 0);
    }
    store<int32_t>(kSideMarks + 4 * index, 0);
    const uint32_t slot = MatchRecord(context).slot_at(index);
    store<uint8_t>(slot + kSlotActive, 1);
    const uint32_t held = kHoldButton << ((16 * index) & 31);
    const uint32_t flags = slot + SlotRecord::kFlags;
    if (load<uint32_t>(kMeter) == 0 && load<uint32_t>(kMeter + 4) == 0 &&
        (load<uint32_t>(context.address + kHeldButtons) & held) != 0) {
        store<uint32_t>(flags, load<uint32_t>(flags) | 1);
    } else {
        store<uint32_t>(flags, load<uint32_t>(flags) & ~1u);
    }
    call_game(kClearSlotFlag, index);
    return MatchRecord(context).mode();
}

// match_update_slot_roles: the per-frame role update of the two slots chosen for `pad`
// (a byte) by match_side_pair. A slot whose state is unset (-2) takes the entry
// of the role table 0C1359B2 (two s8 per state, column chosen by whether the
// pad holds the three buttons 4, 512 and 1024 in its half of the held mask)
// as its +10 code, the column going to +7; the other slot takes one of its
// two entries (the second is tried first when match_slot_state_allows allows it).
// Then match_settle_slot_transitions settles the transitions, and for each side slot (0, 1)
// with a set state the presentation entry is told its state
// (mode_set_entry_state) when its +9 code differs or its transition bytes
// are 0/1, the effect is sent when its +12 is 1, and the no-op hook runs for
// state 18 with the hold word set.
void update_slot_roles(ContextPointer context, uint32_t pad) {
    constexpr uint32_t kPickSlots = 0x0C0ABBA0;        // match_side_pair(pad, &first, &second)
    constexpr uint32_t kGetSlotState = 0x0C0AC750;     // match_get_slot_state(slot)
    constexpr uint32_t kStateAllows = 0x0C0AC48A;      // match_slot_state_allows(slot, wanted)
    constexpr uint32_t kSettle = 0x0C0AC5B4;           // match_settle_slot_transitions(slot)
    constexpr uint32_t kSetEntryState = 0x0C0E0508;    // mode_set_entry_state(entry, state, sub-state)
    constexpr uint32_t kSendEffect = 0x0C0E056A;       // effect_send_stub(entry, state, sub-state)
    constexpr uint32_t kNoopHook = 0x0C116BC0;         // match_slot_role_hook_noop(state, entry, 1)
    constexpr uint32_t kRoleTable = 0x0C1359B2;        // s8 pairs per state code
    constexpr uint32_t kHeldButtons = 0x3C;            // controller: u32, 16 bits per pad
    constexpr uint32_t kChordButtons[] = {4, 1024, 512};
    constexpr uint32_t kSubState = 0x07, kStateByte = 0x08, kPreviousCode = 0x09, kRoleCode = 0x0A;
    constexpr uint32_t kTransition = 0x0C, kTransitionSet = 0x0D;
    constexpr int8_t kUnset = -2, kHoldState = 18;
    // Locals of the original frame.
    constexpr uint32_t kFirst = 0, kSecond = 4, kPad = 8, kRecordCopy = 12, kRecord = 16, kFirstState = 20;
    GuestFrame frame(48);    // r9..r13, pr and 24 bytes of locals

    store<uint8_t>(frame[kPad], static_cast<uint8_t>(pad));
    store<int32_t>(frame[kSecond], kUnset);
    store<int32_t>(frame[kFirst], kUnset);
    call_game(kPickSlots, static_cast<uint32_t>(load<uint8_t>(frame[kPad])), frame[kFirst], frame[kSecond]);
    const uint32_t record = load<uint32_t>(context.address + 12);
    store<uint32_t>(frame[kRecord], record);
    const auto slot = [&](uint32_t local) {
        return load<uint32_t>(context.address + 12) + 0x24 + 0x24 * load<uint32_t>(frame[local]);
    };
    store<int8_t>(frame[kFirstState], load<int8_t>(record + 0x24 + 0x24 * load<uint32_t>(frame[kFirst]) + kStateByte));
    const int8_t second_state = load<int8_t>(record + 0x24 + 0x24 * load<uint32_t>(frame[kSecond]) + kStateByte);

    const uint32_t held = load<uint32_t>(context.address + kHeldButtons);
    const uint32_t shift = (16 * static_cast<uint32_t>(load<uint8_t>(frame[kPad]))) & 31;
    bool chord = true;
    for (const uint32_t button : kChordButtons) {
        if ((held & (button << shift)) == 0) {
            chord = false;
            break;
        }
    }
    const auto role = [](int8_t state, int8_t column) {
        return load<int8_t>(kRoleTable + 2 * static_cast<uint32_t>(static_cast<int32_t>(state)) +
                            static_cast<uint32_t>(static_cast<int32_t>(column)));
    };

    if (static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, load<uint32_t>(frame[kFirst]))) == kUnset) {
        const int8_t column = chord ? 1 : 0;
        const int8_t code = role(load<int8_t>(frame[kFirstState]), column);
        store<int8_t>(slot(kFirst) + kSubState, column);
        store<int8_t>(slot(kFirst) + kRoleCode, code);
    }
    if (second_state != kUnset) {
        const int8_t preferred_column = chord ? 1 : 0, fallback_column = chord ? 0 : 1;
        const int8_t preferred = role(second_state, preferred_column);
        const int8_t fallback = role(second_state, fallback_column);
        int8_t column = preferred_column, code = preferred;
        if (call_game<int32_t>(kStateAllows, load<uint32_t>(frame[kFirst]), static_cast<int32_t>(preferred)) != 0) {
            column = fallback_column;
            code = fallback;
        }
        store<int8_t>(slot(kSecond) + kSubState, column);
        store<int8_t>(slot(kSecond) + kRoleCode, code);
    }

    const uint32_t current = load<uint32_t>(context.address + 12);
    store<uint32_t>(frame[kRecordCopy], current);
    const int8_t state0 = load<int8_t>(current + 0x24 + kStateByte);
    const int8_t state1 = load<int8_t>(current + 0x48 + kStateByte);
    const auto side = [&](uint32_t index) { return load<uint32_t>(context.address + 12) + 0x24 + 0x24 * index; };
    const auto entry_changed = [&](uint32_t index, int8_t state) {
        if (load<int8_t>(side(index) + kPreviousCode) != state) return true;
        return load<int8_t>(side(index) + kTransition) == 0 && load<int8_t>(side(index) + kTransitionSet) == 1;
    };
    const auto sub_state = [&](uint32_t index) { return static_cast<int32_t>(load<int8_t>(side(index) + kSubState)); };
    if (state0 != kUnset) {
        if (state1 != kUnset) call_game(kSettle, load<uint32_t>(frame[kFirst]));
        if (state0 != kUnset && entry_changed(0, state0)) {
            call_game(kSetEntryState, 0, static_cast<int32_t>(state0), sub_state(0));
        }
    }
    if (state1 != kUnset && entry_changed(1, state1)) {
        call_game(kSetEntryState, 1, static_cast<int32_t>(state1), sub_state(1));
    }
    if (state0 != kUnset && load<int8_t>(side(0) + kTransition) == 1) {
        call_game(kSendEffect, 0, static_cast<int32_t>(state0), sub_state(0));
    }
    if (state1 != kUnset && load<int8_t>(side(1) + kTransition) == 1) {
        call_game(kSendEffect, 1, static_cast<int32_t>(state1), sub_state(1));
    }
    if (state0 == kHoldState && load<int32_t>(side(0) + SlotRecord::kHold) == 1) {
        call_game(kNoopHook, static_cast<int32_t>(state0), 0, 1);
    }
    if (state1 == kHoldState && load<int32_t>(side(1) + SlotRecord::kHold) == 1) {
        call_game(kNoopHook, static_cast<int32_t>(state1), 1, 1);
    }
}

// match_finish_side_game (0C0ABE58): closes the game `side` played: buckets its play time (slot word +0) in the
// statistics and clears it, commits the save block, counts the team in the statistics on the side's first
// game (+4 halfword still 0), bumps that game count, adds the side's score (+14) to its goals-for byte
// (+16) and the other side's score to its goals-against byte (+17), clears the side's slot-table word, and
// finally moves both sides' scores to +15 (last game) and clears them. Returns the record's mode byte.
int32_t finish_side_game(ContextPointer context, uint32_t side) {
    constexpr uint32_t kRecordDuration = 0x0C076CB4;   // stat_record_duration(frames)
    constexpr uint32_t kBumpAndCommit = 0x0C076B9C;    // save_bump_and_commit(side)
    constexpr uint32_t kRecordKindCount = 0x0C076E1E;  // stat_record_kind_count(team)
    constexpr uint32_t kClearSlotWord = 0x0C0CD32C;    // engine_clear_slot_word(side)
    constexpr uint32_t kPlayTime = 0x00, kGames = 0x04, kLastScore = 0x0F, kGoalsFor = 0x10, kGoalsAgainst = 0x11;
    constexpr uint32_t kSlotBytes = 0x24;
    // Saved r11..r13, pr and two locals.
    GuestFrame frame(24);
    const uint32_t index = side & 0xFF;
    const MatchRecord record(context);
    const uint32_t slot = record.slot_at(index);
    const uint32_t other = record.slot_at(index ^ 1);
    call_game(kRecordDuration, load<uint32_t>(slot + kPlayTime));
    store<uint32_t>(slot + kPlayTime, 0);
    call_game(kBumpAndCommit, side);
    if (load<int16_t>(slot + kGames) == 0) {
        call_game(kRecordKindCount, static_cast<uint32_t>(MatchRecord(context).team()));
    }
    store<int16_t>(slot + kGames, static_cast<int16_t>(load<int16_t>(slot + kGames) + 1));
    const auto add_byte = [](uint32_t address, uint8_t amount) {
        store<uint8_t>(address, static_cast<uint8_t>(load<uint8_t>(address) + amount));
    };
    add_byte(slot + kGoalsFor, load<uint8_t>(slot + SlotRecord::kCounter));
    add_byte(slot + kGoalsAgainst, load<uint8_t>(other + SlotRecord::kCounter));
    call_game(kClearSlotWord, side);
    // The record is looked up again for each side.
    for (uint32_t offset = 0; offset < kSideCount * kSlotBytes; offset += kSlotBytes) {
        const uint32_t each = MatchRecord(context).slot_at(0) + offset;
        store<uint8_t>(each + kLastScore, load<uint8_t>(each + SlotRecord::kCounter));
        store<uint8_t>(each + SlotRecord::kCounter, 0);
    }
    return MatchRecord(context).mode();
}

// match_close_side_session: closes the session of `side` (its meaning in the game is not established; it records the side's
// statistics and hands the current slot on). While the match state's halfword +8 is non-zero it only stores, at
// 0C25B785, the side - or the other side when the state's word +84 is not 1 - and returns that word. Otherwise
// it clears the side's slot byte +24 and, by the match record's mode byte (+8):
// * mode 0: counts the record's kind (+11) when the slot's halfword +4 is zero, closes the side's records (below)
//   and sets mode 2;
// * mode 1: closes the records and sets mode 0; bumps the byte +1 of the controller's +0x20 record (capped at 3),
//   or clears it when the side is the current slot (+10) and the record's +11 or the slot's +6 byte is set;
//   re-initialises the side's slot; clears flag bits 8 and 6 of the other slot unless its state (+8) equals the
//   record's byte +34; when the state's +8 is zero and the side is current, the competition record (0C2E4B74) is
//   reset and the other side becomes current; then the current slot's byte +14 moves to +15 and to the +0x1C
//   record's byte +209, +14 is cleared, +6 counted up, and the record's byte +33 set.
// Closing the records adds the record's two totals (+0, +4) to the statistics and clears them, records the slot's
// duration word (+0) and clears it, and runs stat_record_session for the side. In every case but the first, the slot word
// is cleared (engine_clear_slot_word), so is the side's mark at 0C2C0248 - and the other side's in mode 2 - and the
// mode byte is returned.
int32_t close_side_session(ContextPointer context, uint32_t side) {
    constexpr uint32_t kStatRecordKindCount = 0x0C076E1E;   // stat_record_kind_count(kind)
    constexpr uint32_t kStatAddTotals = 0x0C076E0A;         // stat_add_totals(a, b)
    constexpr uint32_t kStatRecordDuration = 0x0C076CB4;    // stat_record_duration(frames)
    constexpr uint32_t kStatSideRecord = 0x0C076CFE;        // stat_record_session(side)
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;        // match_init_slot_record(side)
    constexpr uint32_t kInitCompetition = 0x0C108648;       // team_init_competition_record(record)
    constexpr uint32_t kClearSlotWord = 0x0C0CD32C;         // engine_clear_slot_word(side)
    constexpr uint32_t kPendingSide = 0x0C25B785;           // u8
    constexpr uint32_t kCompetitionRecord = 0x0C2E4B74;     // u32
    constexpr uint32_t kSideMarks = 0x0C2C0248;             // u32 per side
    constexpr uint32_t kStateHalf08 = 0x08, kStateWord84 = 84;
    constexpr uint32_t kRecordTotalA = 0x00, kRecordTotalB = 0x04, kRecordMode = 0x08, kRecordCurrent = 0x0A;
    constexpr uint32_t kRecordKind = 0x0B, kRecordByte33 = 33, kRecordByte34 = 34;
    constexpr uint32_t kSlotDuration = 0x00, kSlotHalf04 = 0x04, kSlotByte06 = 0x06, kSlotState = 0x08;
    constexpr uint32_t kSlotByte14 = 0x0E, kSlotByte15 = 0x0F, kSlotByte24 = 0x18, kSlotFlags = 0x1C;
    constexpr uint32_t kTurnRecord = 0x20, kTurnCount = 1, kCopyRecord = 0x1C, kCopyByte = 209;
    constexpr uint32_t kClearBit8 = 0xFFFFFEFF, kClearBit6 = 0xFFFFFFBF;
    constexpr uint8_t kModeFirst = 0, kModeSecond = 1, kModeAfterFirst = 2;
    constexpr uint8_t kTurnCountCap = 3;
    constexpr int32_t kSamePending = 1;
    const MatchContext controller(context);
    const auto record = [&] { return load<uint32_t>(context.address + 0x0C); };
    const auto turn_count = [&] { return load<uint32_t>(context.address + kTurnRecord) + kTurnCount; };
    // Saved r8..r13, pr and two locals.
    GuestFrame frame(36);

    if (load<int16_t>(controller.match_state() + kStateHalf08) != 0) {
        const int32_t word = load<int32_t>(controller.match_state() + kStateWord84);
        store<uint8_t>(kPendingSide, static_cast<uint8_t>(word == kSamePending ? side : side ^ 1));
        return word;
    }
    const uint32_t sideIndex = side & 0xFF, otherSide = sideIndex ^ 1;
    const uint32_t slots = record() + 0x24;
    const uint32_t slotSide = slots + 0x24 * sideIndex, slotOther = slots + 0x24 * otherSide;
    store<uint8_t>(slotSide + kSlotByte24, 0);

    const auto close_records = [&] {
        const uint32_t totals = record();
        call_game(kStatAddTotals, load<uint32_t>(totals + kRecordTotalA), load<uint32_t>(totals + kRecordTotalB));
        const uint32_t cleared = record();
        store<uint32_t>(cleared + kRecordTotalB, 0);
        store<uint32_t>(cleared + kRecordTotalA, 0);
        call_game(kStatRecordDuration, load<uint32_t>(slotSide + kSlotDuration));
        store<uint32_t>(slotSide + kSlotDuration, 0);
        call_game(kStatSideRecord, side);
    };
    const uint8_t mode = load<uint8_t>(record() + kRecordMode);
    if (mode == kModeFirst) {
        if (load<int16_t>(slotSide + kSlotHalf04) == 0) {
            call_game(kStatRecordKindCount, static_cast<uint32_t>(load<uint8_t>(record() + kRecordKind)));
        }
        close_records();
        store<uint8_t>(record() + kRecordMode, kModeAfterFirst);
    } else if (mode == kModeSecond) {
        close_records();
        store<uint8_t>(record() + kRecordMode, kModeFirst);
        const uint8_t count = static_cast<uint8_t>(load<int8_t>(turn_count()) + 1);
        store<uint8_t>(turn_count(), count);
        if (count > kTurnCountCap) store<uint8_t>(turn_count(), kTurnCountCap);
        if (load<int8_t>(record() + kRecordCurrent) == static_cast<int32_t>(sideIndex) &&
            (load<int8_t>(record() + kRecordKind) != 0 || load<int8_t>(slotSide + kSlotByte06) != 0)) {
            store<uint8_t>(turn_count(), 0);
        }
        call_game(kInitSlotRecord, sideIndex);
        if (load<int8_t>(slotOther + kSlotState) != load<int8_t>(record() + kRecordByte34)) {
            store<uint32_t>(slotOther + kSlotFlags, load<uint32_t>(slotOther + kSlotFlags) & kClearBit8);
            store<uint32_t>(slotOther + kSlotFlags, load<uint32_t>(slotOther + kSlotFlags) & kClearBit6);
        }
        if (load<int16_t>(controller.match_state() + kStateHalf08) == 0 &&
            load<int8_t>(record() + kRecordCurrent) == static_cast<int32_t>(sideIndex)) {
            call_game(kInitCompetition, load<uint32_t>(kCompetitionRecord));
            store<uint8_t>(record() + kRecordCurrent, static_cast<uint8_t>(otherSide));
            store<uint8_t>(record() + kRecordKind, 0);
        }
        const int32_t currentIndex = load<int8_t>(record() + kRecordCurrent);
        const uint32_t current = record() + 0x24 + 0x24 * static_cast<uint32_t>(currentIndex);
        store<int8_t>(load<uint32_t>(context.address + kCopyRecord) + kCopyByte, load<int8_t>(current + kSlotByte14));
        store<int8_t>(current + kSlotByte15, load<int8_t>(current + kSlotByte14));
        store<uint8_t>(current + kSlotByte14, 0);
        store<int8_t>(current + kSlotByte06, static_cast<int8_t>(load<int8_t>(current + kSlotByte06) + 1));
        store<uint8_t>(record() + kRecordByte33, 1);
    }
    call_game(kClearSlotWord, side);
    store<uint32_t>(kSideMarks + 4 * sideIndex, 0);
    if (load<uint8_t>(record() + kRecordMode) == kModeAfterFirst) store<uint32_t>(kSideMarks + 4 * otherSide, 0);
    return load<int8_t>(record() + kRecordMode);
}

// match_slot_transition_apply: moves the slots of a side pair to their next
// state codes. match_side_pair gives the pair (first, second) for `side`; the
// table at 0C1359B2 holds two s8 next codes per state code, the column picked
// by `flag` (column 1 when it is set). A first slot whose current code
// (match_get_slot_state) is none takes the flag's column: it is stored in its
// byte +7 and the code from that column in its +10. A second slot with a state
// takes the flag's column too, or the other column when match_slot_state_allows
// accepts that column's code for the first slot. Then, when both sides have a
// state, match_settle_slot_transitions runs for the first slot, and each side
// with a state notifies mode_set_entry_state (side, state, byte +7) - unless
// its byte +9 equals its state and its transition bytes (+12, +13) are not
// exactly 0 and 1 - and effect_send_stub when its +12 is 1. A side in state 18
// whose word +32 is 1 also calls an empty hook.
void slot_transition_apply(ContextPointer context, uint32_t side, uint32_t flag) {
    constexpr uint32_t kSidePair = 0x0C0ABBA0;           // match_side_pair(side, &first, &second)
    constexpr uint32_t kGetSlotState = 0x0C0AC750;       // match_get_slot_state(slot)
    constexpr uint32_t kStateAllows = 0x0C0AC48A;        // match_slot_state_allows(slot, code)
    constexpr uint32_t kSettleTransitions = 0x0C0AC5B4;  // match_settle_slot_transitions(slot)
    constexpr uint32_t kSetEntryState = 0x0C0E0508;      // mode_set_entry_state(side, state, column)
    constexpr uint32_t kEffectSend = 0x0C0E056A;         // effect_send_stub(side, state, column)
    constexpr uint32_t kEmptyHook = 0x0C116BC0;          // match_slot_role_hook_noop(state, side, 1)
    constexpr uint32_t kNextCodes = 0x0C1359B2;          // s8 pairs per state code
    constexpr uint32_t kColumn = 0x07, kState = 0x08, kStateEcho = 0x09, kNextCode = 0x0A;
    constexpr uint32_t kTransition = 0x0C, kTransitionSet = 0x0D, kHoldWord = 0x20;
    constexpr int32_t kNone = -2;
    constexpr int8_t kHookState = 18;
    // Locals of the original frame: the pair the callee fills in.
    constexpr uint32_t kFirst = 0, kSecond = 4;
    GuestFrame frame(48);    // r9..r13, pr and 24 bytes of locals

    store<int32_t>(frame[kSecond], kNone);
    store<int32_t>(frame[kFirst], kNone);
    call_game(kSidePair, side & 0xFF, frame[kFirst], frame[kSecond]);
    const auto slot = [&](uint32_t index) { return MatchRecord(context).slot_at(index); };
    const auto next_code = [](int8_t code, uint32_t column) {
        return load<int8_t>(kNextCodes + 2 * static_cast<uint32_t>(static_cast<int32_t>(code)) + column);
    };
    const uint32_t flagColumn = flag != 0 ? 1 : 0;

    const int8_t firstState = load<int8_t>(slot(load<uint32_t>(frame[kFirst])) + kState);
    const int8_t secondState = load<int8_t>(slot(load<uint32_t>(frame[kSecond])) + kState);
    if (static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, load<uint32_t>(frame[kFirst]))) == kNone) {
        const int8_t code = next_code(firstState, flagColumn);
        store<uint8_t>(slot(load<uint32_t>(frame[kFirst])) + kColumn, static_cast<uint8_t>(flagColumn));
        store<int8_t>(slot(load<uint32_t>(frame[kFirst])) + kNextCode, code);
    }
    if (secondState != kNone) {
        const uint32_t otherColumn = flagColumn ^ 1;
        const int8_t flagCode = next_code(secondState, flagColumn);
        const int8_t otherCode = next_code(secondState, otherColumn);
        const bool allowed = call_game<int32_t>(kStateAllows, load<uint32_t>(frame[kFirst]),
                                                static_cast<uint32_t>(static_cast<int32_t>(flagCode))) != 0;
        const uint32_t column = allowed ? otherColumn : flagColumn;
        const int8_t code = allowed ? otherCode : flagCode;
        store<uint8_t>(slot(load<uint32_t>(frame[kSecond])) + kColumn, static_cast<uint8_t>(column));
        store<int8_t>(slot(load<uint32_t>(frame[kSecond])) + kNextCode, code);
    }

    const int8_t state0 = load<int8_t>(slot(0) + kState);
    const int8_t state1 = load<int8_t>(slot(1) + kState);
    if (state0 != kNone && state1 != kNone) call_game(kSettleTransitions, load<uint32_t>(frame[kFirst]));
    const auto notify_entry = [&](uint32_t which, int8_t state) {
        if (state == kNone) return;
        if (load<int8_t>(slot(which) + kStateEcho) == state &&
            (load<int8_t>(slot(which) + kTransition) != 0 || load<int8_t>(slot(which) + kTransitionSet) != 1)) {
            return;
        }
        call_game(kSetEntryState, which, static_cast<uint32_t>(static_cast<int32_t>(state)),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(slot(which) + kColumn))));
    };
    notify_entry(0, state0);
    notify_entry(1, state1);
    const auto send_effect = [&](uint32_t which, int8_t state) {
        if (state == kNone || load<int8_t>(slot(which) + kTransition) != 1) return;
        call_game(kEffectSend, which, static_cast<uint32_t>(static_cast<int32_t>(state)),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(slot(which) + kColumn))));
    };
    send_effect(0, state0);
    send_effect(1, state1);
    if (state0 == kHookState && load<int32_t>(slot(0) + kHoldWord) == 1) {
        call_game(kEmptyHook, static_cast<uint32_t>(static_cast<int32_t>(state0)), 0u, 1u);
    }
    if (state1 == kHookState && load<int32_t>(slot(1) + kHoldWord) == 1) {
        call_game(kEmptyHook, static_cast<uint32_t>(static_cast<int32_t>(state1)), 1u, 1u);
    }
}

// match_close_current_side_game: closes the game of the current side (the match record's slot +10): counts the record's
// byte +11 up (twice when it was 4 and `single` is zero), copies the side's score (+14) to byte +209 of the
// controller's +0x1C record, adds it to the side's goals-for byte (+16) and the other side's score to its goals-against
// byte (+17), moves it to +15 (last game) and clears it, re-initialises the other side's slot, counts the byte +1 of
// the controller's +0x20 record up (capped at 3) and clears the record's byte +33. The two slots are the ones of the
// record as it was on entry; the record pointer itself is re-read for every later access.
void close_current_side_game(uint32_t single, ContextPointer context) {
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;        // match_init_slot_record(side)
    constexpr uint32_t kRecordByte11 = 0x0B, kRecordByte33 = 33;
    constexpr uint32_t kSlotScore = 0x0E, kSlotLastScore = 0x0F, kSlotGoalsFor = 0x10, kSlotGoalsAgainst = 0x11;
    constexpr uint32_t kCopyRecord = 0x1C, kCopyByte = 209, kTurnRecord = 0x20, kTurnCount = 1;
    constexpr uint8_t kByte11Doubled = 4;
    constexpr int32_t kTurnCountCap = 3;
    const auto record = [&] { return load<uint32_t>(context.address + 0x0C); };
    const auto add_byte = [](uint32_t address, int8_t amount) {
        store<int8_t>(address, static_cast<int8_t>(load<int8_t>(address) + amount));
    };
    // Saved r13 and pr.
    GuestFrame frame(8);
    const MatchRecord entryRecord(record());
    const int32_t current = entryRecord.current_slot();
    const uint32_t other = static_cast<uint32_t>(current) ^ 1;
    const uint32_t slot = entryRecord.slot_at(static_cast<uint32_t>(current));
    const uint32_t otherSlot = entryRecord.slot_at(other);
    if (load<uint8_t>(entryRecord.address() + kRecordByte11) == kByte11Doubled && (single & 0xFF) == 0) {
        add_byte(record() + kRecordByte11, 1);
    }
    add_byte(record() + kRecordByte11, 1);
    store<int8_t>(load<uint32_t>(context.address + kCopyRecord) + kCopyByte, load<int8_t>(slot + kSlotScore));
    add_byte(slot + kSlotGoalsFor, load<int8_t>(slot + kSlotScore));
    add_byte(slot + kSlotGoalsAgainst, load<int8_t>(otherSlot + kSlotScore));
    store<int8_t>(slot + kSlotLastScore, load<int8_t>(slot + kSlotScore));
    store<int8_t>(slot + kSlotScore, 0);
    call_game(kInitSlotRecord, other);
    const uint32_t turnCount = load<uint32_t>(context.address + kTurnRecord) + kTurnCount;
    const int8_t turns = static_cast<int8_t>(load<int8_t>(turnCount) + 1);
    store<int8_t>(turnCount, turns);
    if (static_cast<uint8_t>(turns) > kTurnCountCap) {
        store<int8_t>(load<uint32_t>(context.address + kTurnRecord) + kTurnCount, kTurnCountCap);
    }
    store<uint8_t>(record() + kRecordByte33, 0);
}

// match_apply_side_setting_bits: copies three bits of `side`'s setting byte in `settings` (+18 for side 0, +16 for the
// other) into the side's slot record: bit 2 (0x04) to byte +7, bit 0 to byte +12 and bit 1 (0x02) to the hold word +32,
// each as 0 or 1. The byte is read once per bit and the match record once per store, as in the original.
void apply_side_setting_bits(uint32_t settings, uint32_t side, ContextPointer context) {
    constexpr uint32_t kFirstSideByte = 18, kOtherSideByte = 16;
    constexpr uint32_t kSlotByte7 = 7, kSlotByte12 = 12;
    constexpr uint8_t kBitForByte7 = 0x04, kBitForByte12 = 0x01, kBitForHold = 0x02;
    const uint32_t setting = settings + (side == 0 ? kFirstSideByte : kOtherSideByte);
    const auto bit = [&](uint8_t mask) { return static_cast<uint8_t>((load<int8_t>(setting) & mask) != 0 ? 1 : 0); };
    const uint8_t byte7 = bit(kBitForByte7);
    const uint8_t byte12 = static_cast<uint8_t>(load<int8_t>(setting) & kBitForByte12);
    const int32_t hold = bit(kBitForHold);
    store<uint8_t>(MatchRecord(context).slot_at(side) + kSlotByte7, byte7);
    store<uint8_t>(MatchRecord(context).slot_at(side) + kSlotByte12, byte12);
    store<int32_t>(MatchRecord(context).slot_at(side) + SlotRecord::kHold, hold);
}

// match_second_side_won: 1 when the second side has won: its score (slot byte +14) is above the first side's (compared
// as unsigned words of the sign-extended bytes, as the original does), or the scores are level, the match mode's
// setting A is set and the shootout result (byte +125 of the controller's +0x18 record) is 2. Otherwise 0.
int32_t second_side_won(ContextPointer context) {
    constexpr uint32_t kModeSettingA = 0x0C1130EE;      // match_mode_setting_column3() -> u8
    constexpr uint32_t kFlaggedState = 0x18, kShootoutResult = 125;
    constexpr uint8_t kSecondSideResult = 2;
    // Saved pr and two locals.
    GuestFrame frame(12);
    const auto score = [&](uint32_t side) {
        return static_cast<uint32_t>(
            static_cast<int32_t>(load<int8_t>(MatchRecord(context).slot_at(side) + SlotRecord::kCounter)));
    };
    if (score(0) != score(1)) {
        // The record is looked up again for the second comparison.
        return score(0) > score(1) ? 0 : 1;
    }
    if ((call_game<uint32_t>(kModeSettingA) & 0xFF) == 0) return 0;
    const uint32_t flagged = load<uint32_t>(context.address + kFlaggedState);
    return load<uint8_t>(flagged + kShootoutResult) == kSecondSideResult ? 1 : 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0ABD48, match_inc_team_counter, game::match::inc_team_counter)
VS2_GAME_FUNCTION(0x0C0AC1FC, match_set_slot_value, game::match::set_slot_value)
VS2_GAME_FUNCTION(0x0C0AC750, match_get_slot_state, game::match::get_slot_state)
VS2_GAME_FUNCTION(0x0C0AC798, match_cache_slot_states, game::match::cache_slot_states)
VS2_GAME_FUNCTION(0x0C0ACD7C, goal_is_clear_to_score, game::match::goal_is_clear_to_score)
VS2_GAME_FUNCTION(0x0C0ACDA0, match_clamp_slot_index, game::match::clamp_slot_index)
VS2_GAME_FUNCTION(0x0C0AD224, match_swap_team_leader, game::match::swap_team_leader)
VS2_GAME_FUNCTION(0x0C0AD2F4, match_set_slot_field_36, game::match::set_slot_field_36)
VS2_GAME_FUNCTION(0x0C0AD3D6, match_slot_flag_check, game::match::slot_flag_check)
VS2_GAME_FUNCTION(0x0C0AD632, match_slot_is_hold, game::match::slot_is_hold)
VS2_GAME_FUNCTION(0x0C0AC6E4, match_slot_can_act, game::match::slot_can_act)
VS2_GAME_FUNCTION(0x0C094848, match_sides_state_pair, game::match::sides_state_pair)
VS2_GAME_FUNCTION(0x0C0AC7DC, match_update_slot_offsets, game::match::update_slot_offsets)
VS2_GAME_FUNCTION(0x0C0ABC3A, match_init_slot_record, game::match::init_slot_record)
VS2_GAME_FUNCTION(0x0C0AB4B4, match_slot_timing_check, game::match::slot_timing_check)
VS2_GAME_FUNCTION(0x0C0E883E, team_stat_inc_02, game::match::team_stat_inc_02)
VS2_GAME_FUNCTION(0x0C0E88D6, team_stat_inc_03, game::match::team_stat_inc_03)
VS2_GAME_FUNCTION(0x0C0E88FE, team_stat_inc_04, game::match::team_stat_inc_04)
VS2_GAME_FUNCTION(0x0C0E88A4, team_stat_add_10, game::match::team_stat_add_10)
VS2_GAME_FUNCTION(0x0C0E8A34, team_calc_possession_pct, game::match::team_calc_possession_pct)
VS2_GAME_FUNCTION(0x0C0AC48A, match_slot_state_allows, game::match::slot_state_allows)
VS2_GAME_FUNCTION(0x0C0AC5B4, match_settle_slot_transitions, game::match::settle_slot_transitions)
VS2_GAME_FUNCTION(0x0C0ABD80, match_begin_side_turn, game::match::begin_side_turn)
VS2_GAME_FUNCTION(0x0C0AC22C, match_update_slot_roles, game::match::update_slot_roles)
VS2_GAME_FUNCTION(0x0C0ABE58, match_finish_side_game, game::match::finish_side_game)
VS2_GAME_FUNCTION(0x0C0ABFB4, match_close_side_session, game::match::close_side_session)
VS2_GAME_FUNCTION(0x0C085A8C, match_slot_transition_apply, game::match::slot_transition_apply)
VS2_GAME_FUNCTION(0x0C0ABF14, match_close_current_side_game, game::match::close_current_side_game)
VS2_GAME_FUNCTION(0x0C0D1EFC, match_apply_side_setting_bits, game::match::apply_side_setting_bits)
VS2_GAME_FUNCTION(0x0C0E8820, team_stat_set_01, game::match::team_stat_set_01)
VS2_GAME_FUNCTION(0x0C0E9B1A, match_second_side_won, game::match::second_side_won)
