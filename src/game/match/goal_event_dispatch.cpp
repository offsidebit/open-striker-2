// match_goal_event_dispatch (record): the crowd chant state machine of match mode 3. The record (state +0) picks a
// chant table for the leading side (+24), shows its entries on the 96 crowd members (byte +1 of the records listed
// at 0C2E42A8) and moves through the states: 0 waits for both side levels (+12, +16) to reach 120 and starts a
// chant, 1 plays its messages until a side's level reaches 840, 2 steps to the next entry, 3 plays effect 313, 4/5/6
// wait on the match owner and the balance. The balance (s16 0C2E2098) and the focus word 0C2E2060 come from the
// match_update_balance step at the head.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kUpdateBalance = 0x0C094D98;   // match_update_balance(focus)
constexpr uint32_t kPickEventDelay = 0x0C094D26;  // match_pick_event_delay(focus)
constexpr uint32_t kSendMessage = 0x0C0948D8;     // match_send_event_message(focus)
constexpr uint32_t kOwnerByte = 0x0C094F76;       // ai_match_owner_byte()
constexpr uint32_t kCrowdReaction = 0x0C094618;   // match_goal_crowd_reaction(side)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;    // rand_float_abs()
constexpr uint32_t kPlayEffect = 0x0C11603E;      // snd_play_se_command_2(effect)

constexpr uint32_t kFocus = 0x0C2E2060, kBalance = 0x0C2E2098, kHeldFlag = 0x0C2E20A4;
constexpr uint32_t kCrowd = 0x0C2E42A8, kCrowdBytes = 384;   // 96 record pointers
constexpr uint32_t kChantTables = 0x0C134428;     // per team code: entry count, entry table
constexpr uint32_t kDefaultChant = 0x0C1343C8, kDefaultCount = 8;

constexpr uint32_t kCtxPlayers = 8, kCtxOptions = 12, kCtxState = 52, kCtxTeams = 76;
// Record fields.
constexpr uint32_t kState = 0, kCount = 4, kLevels = 12, kDelay = 20, kSide = 24, kEntry = 28, kEntries = 32,
                   kTable = 36;
constexpr uint32_t kEntryBytes = 12;
constexpr int32_t kStartLevel = 120, kFullLevel = 840, kRestartLevel = 90;
constexpr int16_t kSharedMode = 19;

uint32_t ctx(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }
int16_t sub_mode(ContextPointer context) { return load<int16_t>(ctx(context, kCtxState) + 16); }
int32_t word(uint32_t record, uint32_t offset) { return load<int32_t>(record + offset); }
uint32_t side_team(ContextPointer context, uint32_t record) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * load<uint32_t>(record + kSide));
}

// Shows the current entry's byte on every crowd member.
void show_entry(uint32_t record, uint32_t loopHead) {
    for (uint32_t member = kCrowd; member < kCrowd + kCrowdBytes; member += 4) {
        loop_back_edge(loopHead);
        const uint32_t entry = load<uint32_t>(record + kTable) + kEntryBytes * load<uint32_t>(record + kEntry);
        store<int8_t>(load<uint32_t>(member) + 1, load<int8_t>(entry));
    }
}

// rand_float_abs() * (entries - 1), truncated to a byte, plus 1.
int32_t random_entry(uint32_t record) {
    const float random = call_game<float>(kRandFloatAbs);
    const float range = static_cast<float>(word(record, kEntries) - 1);
    return static_cast<int32_t>(static_cast<uint8_t>(op_ftrc(random * range))) + 1;
}

// The first entry of a new chant: the original's clamp to 1..entries-1, evaluated as it was compiled (every operand
// re-evaluated, so up to three random draws; the second draw runs with the bound pushed on the stack).
int32_t first_entry(uint32_t record) {
    // The bound is computed and pushed before the draw; the draw itself reloads the entry count.
    int32_t bound = 0;
    const auto pushed_draw = [&]() {
        bound = word(record, kEntries) - 1;
        PushedWords pushed{static_cast<uint32_t>(bound)};
        return random_entry(record);
    };
    if (word(record, kEntries) - 1 >= 1) {
        if (1 > random_entry(record)) return 1;
        const int32_t drawn = pushed_draw();
        if (bound < drawn) return word(record, kEntries) - 1;
        return random_entry(record);
    }
    const int32_t drawn = pushed_draw();
    if (bound > drawn) return word(record, kEntries) - 1;
    if (1 >= random_entry(record)) return random_entry(record);
    return 1;
}

}  // namespace

void goal_event_dispatch(uint32_t record, ContextPointer context) {
    {
        GuestFrame frame(36);   // r8..r13, pr and two local words
        if (load<int16_t>(ctx(context, kCtxState) + 4) != 3) return;
        call_game(kUpdateBalance, load<uint32_t>(kFocus));
        // The leading side by the options record's side bytes +50 / +86 (compared as unsigned words): 0, 1, or -2
        // for a tie.
        int32_t leader;
        {
            const uint32_t options = ctx(context, kCtxOptions);
            store<uint32_t>(frame[4], options);
            if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(options + 50))) >
                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(options + 86)))) {
                leader = 0;
            } else {
                const uint32_t again = ctx(context, kCtxOptions);
                store<uint32_t>(frame[0], again);
                leader = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(again + 50))) >=
                                 static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(again + 86)))
                             ? -2
                             : 1;
            }
        }
        const uint32_t state = load<uint32_t>(record + kState);
        const int16_t balance = load<int16_t>(kBalance);
        const uint32_t focus = load<uint32_t>(kFocus);
        const auto owner_is_side = [&]() {
            const int32_t owner = call_game<int32_t>(kOwnerByte);
            store<int32_t>(frame[0] - 4, owner);   // pushed while the side's team is looked up
            return owner == static_cast<int32_t>(load<int8_t>(side_team(context, record) + 1));
        };
        const auto held_by_leader = [&]() { return load<int32_t>(ctx(context, kCtxPlayers) + 88) == leader; };
        switch (state) {
        case 0: {
            if (word(record, kLevels) < kStartLevel) return;
            if (word(record, kLevels + 4) < kStartLevel) return;
            store<uint32_t>(record + kSide, balance >= 0 ? 1 : 0);
            const auto team_code = [&]() {
                const uint32_t block = ctx(context, kCtxOptions) + 36 + 36 * load<uint32_t>(record + kSide);
                return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(block + 8)));
            };
            store<uint32_t>(record + kTable, load<uint32_t>(kChantTables + 8 * team_code() + 4));
            const uint32_t count = load<uint32_t>(kChantTables + 8 * team_code());
            store<uint32_t>(record + kEntries, count);
            if (count == 0) {
                store<uint32_t>(record + kTable, kDefaultChant);
                store<uint32_t>(record + kEntries, kDefaultCount);
            }
            if (sub_mode(context) != kSharedMode) store<int32_t>(record + kEntry, first_entry(record));
            call_game(kPickEventDelay, load<uint32_t>(kFocus));
            show_entry(record, 0x0C094B6C);
            store<uint32_t>(record + kCount, 0);
            store<uint32_t>(record + kState, 1);
            return;
        }
        case 1: {
            if (word(record, kLevels + 4 * load<uint32_t>(record + kSide)) >= kFullLevel) {
                const int32_t side = word(record, kSide);
                const bool swing = (side == 0 && balance > 200) || (side == 1 && balance < -200);
                if (swing) {
                    call_game(kSendMessage, focus);
                    for (uint32_t member = kCrowd; member < kCrowd + kCrowdBytes; member += 4) {
                        loop_back_edge(0x0C094BBC);
                        store<uint8_t>(load<uint32_t>(member) + 1, 0);
                    }
                    store<int32_t>(record + kLevels, kRestartLevel);
                    store<int32_t>(record + kLevels + 4, kRestartLevel);
                    store<uint32_t>(record + kState, 0);
                    return;
                }
                call_game(kSendMessage, focus);
                if (sub_mode(context) != kSharedMode) {
                    const uint32_t team = side_team(context, record);
                    const uint32_t level = record + kLevels + 4 * signed_index(load<int8_t>(team + 1));
                    if (load<int32_t>(level) >= kFullLevel) {
                        if (owner_is_side()) {
                            store<uint32_t>(record + kState, 3);
                            return;
                        }
                        if (leader != -2 && load<int32_t>(ctx(context, kCtxPlayers) + 56) >= 240 && held_by_leader() &&
                            load<int8_t>(load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(leader)) +
                                         728) == 3) {
                            store<uint32_t>(record + kState, 5);
                            return;
                        }
                    }
                }
                store<uint32_t>(record + kState, 2);
                return;
            }
            if (word(record, kDelay) == 0) return;
            const int32_t delay = word(record, kDelay) - 1;
            store<int32_t>(record + kDelay, delay);
            if (delay != 0) return;
            break;   // the delay ran out: the next message, as a tail call below
        }
        case 2: {
            const int32_t entry = word(record, kEntry) + 1;
            store<int32_t>(record + kEntry, entry);
            if (entry == word(record, kEntries)) store<int32_t>(record + kEntry, 1);
            call_game(kPickEventDelay, load<uint32_t>(kFocus));
            show_entry(record, 0x0C094C98);
            store<int32_t>(record + kLevels, kStartLevel);
            store<int32_t>(record + kLevels + 4, kStartLevel);
            store<int32_t>(record + kCount, word(record, kCount) + 1);
            store<uint32_t>(record + kState, 1);
            return;
        }
        case 3:
            call_game(kPlayEffect, 313);
            store<uint32_t>(record + kState, 4);
            return;
        case 4:
            if (owner_is_side()) return;
            store<uint32_t>(record + kState, 0);
            return;
        case 5:
            if (!held_by_leader()) {
                store<uint32_t>(record + kState, 0);
                return;
            }
            call_game(kCrowdReaction, leader);
            store<uint32_t>(record + kState, 6);
            return;
        case 6:
            if (load<int16_t>(kHeldFlag) != 0 && held_by_leader()) return;
            store<uint32_t>(record + kState, 0);
            return;
        default:
            return;
        }
    }
    tail_call_game(kPickEventDelay, load<uint32_t>(kFocus));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C094966, match_goal_event_dispatch, game::match::goal_event_dispatch)
