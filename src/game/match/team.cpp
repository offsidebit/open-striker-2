// Team tables: the stat table address, a slot-array reset, and the
// initialisation of a team/competition record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {

// team_stat_addr: address of stat entry `index` (0x28 bytes) of `team` (two
// entries, 0x50 bytes) in the table at 0C2E65BC.
uint32_t team_stat_address(uint32_t team, uint32_t index) {
    constexpr uint32_t kTeamStats = 0x0C2E65BC;
    constexpr uint32_t kTeamStride = 0x50, kEntryStride = 0x28;
    return kTeamStats + team * kTeamStride + index * kEntryStride;
}

// team_clear_slot_arrays: resets the two 11-word arrays of the record (callers pass a
// pointer taken from their context at +0x18): words from +0x118 to 0, words
// from +0xEC to -2 (the game's "none" marker), interleaved as the original.
void clear_slot_arrays(uint32_t record) {
    constexpr uint32_t kMarkers = 0xEC, kValues = 0x118;
    constexpr uint32_t kCount = 11;
    constexpr int32_t kNone = -2;
    for (uint32_t i = 0; i < kCount; ++i) {
        store<uint32_t>(record + kValues + 4 * i, 0);
        store<int32_t>(record + kMarkers + 4 * i, kNone);
    }
}

namespace {

// The record initialised by init_competition_record. Its second half is a
// set of byte-pair slots in groups of 8, 4, 2 and 1, each group followed (in a
// parallel area) by one byte per slot; the 8/4/2/1 counts suggest the rounds
// of a knock-out bracket, which is not verified.
class CompetitionRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t marker0() const { return at(0x00); }     // u32, -2 = none
    uint32_t marker1() const { return at(0x04); }     // u32, -2 = none
    uint32_t counters() const { return at(0x08); }    // 38 u32 counters (+0x08..+0x9F)
    static constexpr uint32_t kCounterBytes = 0x98;
    uint32_t byteA0() const { return at(0xA0); }      // u8, cleared
    uint32_t flagA1() const { return at(0xA1); }      // u8, set to 1
    uint32_t wordA4() const { return at(0xA4); }      // u32, cleared

    struct Group {
        uint32_t pairs;     // offset of the byte pairs
        uint32_t singles;   // offset of the parallel single bytes
        uint32_t count;
    };
    static constexpr Group kGroups[] = {{0xA8, 0xC6, 8}, {0xB8, 0xCE, 4}, {0xC0, 0xD2, 2}, {0xC4, 0xD4, 1}};
};

}  // namespace

// team_init_competition_record: initialises a record: two -2 markers, cleared counters, a flag
// set at +0xA1, and every bracket slot cleared (pair high byte, pair low byte,
// then the single byte, slot by slot, as the original).
void init_competition_record(uint32_t recordAddress) {
    constexpr int32_t kNone = -2;
    const CompetitionRecord record(recordAddress);
    store<int32_t>(record.marker1(), kNone);
    store<int32_t>(record.marker0(), kNone);
    for (uint32_t offset = 0; offset < CompetitionRecord::kCounterBytes; offset += 4) {
        store<uint32_t>(record.counters() + offset, 0);
    }
    store<uint8_t>(record.byteA0(), 0);
    store<uint8_t>(record.flagA1(), 1);
    store<uint32_t>(record.wordA4(), 0);
    for (const CompetitionRecord::Group& group : CompetitionRecord::kGroups) {
        for (uint32_t i = 0; i < group.count; ++i) {
            const uint32_t pair = recordAddress + group.pairs + 2 * i;
            store<uint8_t>(pair + 1, 0);
            store<uint8_t>(pair, 0);
            store<uint8_t>(recordAddress + group.singles + i, 0);
        }
    }
}

// team_stat_record_time: writes the match time, in seconds, into both entries of `team`'s statistics (halfword
// +12), together with the match record's +9 byte (byte +11). The time is the 0C17B620 entry (frames) of the phase
// code; when that byte is 2 the entry of the mode setting in 0C17B66C is added and the match state's +56 word
// subtracted, capped at 9999 seconds. The mode setting is asked for twice before the first sum (the first answer is
// unused) and once more for the second.
void stat_record_time(ContextPointer context, uint32_t team) {
    constexpr uint32_t kPhaseCode = 0x0C113164;       // match_phase_stat_code() -> u8 index
    constexpr uint32_t kModeSetting = 0x0C1131AE;     // match_mode_setting_column2() -> u8 index
    constexpr uint32_t kPhaseFrames = 0x0C17B620;     // u32 per phase code
    constexpr uint32_t kModeFrames = 0x0C17B66C;      // u32 per mode setting
    constexpr uint32_t kRecordKind = 9;               // match record: u8 / s8
    constexpr uint32_t kStateUsedFrames = 56;         // match state: u32
    constexpr uint32_t kEntryTime = 12, kEntryKind = 11;
    constexpr uint32_t kFramesPerSecond = 60, kMaxSeconds = 9999;
    constexpr uint8_t kKindWithModeTime = 2;
    const auto record = [&context]() { return load<uint32_t>(context.address + 0x0C); };
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };

    // Saved r12, r13, pr and two locals.
    GuestFrame frame(20);
    const uint32_t phaseFrames = load<uint32_t>(kPhaseFrames + 4 * (call_game<uint32_t>(kPhaseCode) & 0xFF));
    const auto seconds_with_mode = [&]() {
        const uint32_t setting = call_game<uint32_t>(kModeSetting) & 0xFF;
        const uint32_t frames =
            load<uint32_t>(kModeFrames + 4 * setting) + phaseFrames - load<uint32_t>(state() + kStateUsedFrames);
        return game_udiv(frames, kFramesPerSecond);
    };
    uint32_t seconds;
    if (load<uint8_t>(record() + kRecordKind) == kKindWithModeTime) {
        call_game(kModeSetting);
        // Over the cap the first result is replaced; otherwise the time is computed again.
        const uint32_t firstTry = seconds_with_mode();
        seconds = firstTry > kMaxSeconds ? kMaxSeconds : seconds_with_mode();
    } else {
        seconds = game_udiv(phaseFrames, kFramesPerSecond);
    }
    const uint32_t first = team_stat_address(team, 0), second = team_stat_address(team, 1);
    store<uint16_t>(first + kEntryTime, static_cast<uint16_t>(seconds));
    store<uint16_t>(second + kEntryTime, static_cast<uint16_t>(seconds));
    store<int8_t>(first + kEntryKind, load<int8_t>(record() + kRecordKind));
    store<int8_t>(second + kEntryKind, load<int8_t>(record() + kRecordKind));
}

// team_stat_record_goal_time: a goal by `side`: writes its match time, in
// seconds, to the goal record (halfword +14 of 0C29E1A0) and - for the first
// ten goals of the side's statistics entry (team row of the match record's
// +11 byte) - to the entry's list of goal times (halfwords from +20), then
// counts the goal (byte +0, up to 99). Nothing is recorded in match-record
// mode 2.
//
// The time depends on the match record's +9 byte: 0 - the phase code's frames
// (0C17B620) less the match state's +48 word; 1 - the phase's frames; 2 - the
// mode setting's frames (0C17B66C) plus the phase's less the state's +56 word.
// Whole-phase seconds are added on top while the state's +84 word is 1 (kind
// 0; kind 1 also needs mode option bit 1) or with option bit 1 (kind 2), and
// kind 2 adds the mode setting's own seconds when the word at 0C25B77C and the
// state's +84 word are both 1. Only the list entry of kind 2 is capped at 9999;
// like team_stat_record_time, it asks for the mode setting once more before
// the first sum.
void stat_record_goal_time(ContextPointer context, uint32_t side) {
    constexpr uint32_t kPhaseCode = 0x0C113164;       // match_phase_stat_code() -> u8 index
    constexpr uint32_t kModeSetting = 0x0C1131AE;     // match_mode_setting_column2() -> u8 index
    constexpr uint32_t kAllowedBits = 0x0C113202;     // player_mode_allowed_bits(bits)
    constexpr uint32_t kPhaseFrames = 0x0C17B620;     // u32 per phase code
    constexpr uint32_t kModeFrames = 0x0C17B66C;      // u32 per mode setting
    constexpr uint32_t kGoalTime = 0x0C29E1A0 + 14;   // u16 of the goal record
    constexpr uint32_t kExtraTimeFlag = 0x0C25B77C;   // word
    constexpr uint32_t kRecordMode = 8, kRecordKind = 9, kRecordTeam = 11;
    constexpr uint32_t kStateElapsed = 48, kStateUsedFrames = 56, kStateExtra = 84;
    constexpr uint32_t kEntryGoals = 0, kEntryGoalTimes = 20;
    constexpr uint8_t kModeNotRecorded = 2, kListedGoals = 10, kMaxGoals = 99;
    constexpr uint32_t kFramesPerSecond = 60, kMaxSeconds = 9999;
    constexpr uint32_t kOptionBit = 1;
    // Saved r8..r13, pr and a local (`side`, later the phase's frames).
    GuestFrame frame(32);
    const auto record = [&context]() { return load<uint32_t>(context.address + 0x0C); };
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };
    const auto kind = [&]() { return load<uint8_t>(record() + kRecordKind); };
    const auto extraTime = [&]() { return load<uint32_t>(state() + kStateExtra) == 1; };
    const auto optionAllowed = [&]() { return call_game<uint32_t>(kAllowedBits, kOptionBit) != 0; };
    const auto modeFrames = [&]() {
        return load<uint32_t>(kModeFrames + 4 * (call_game<uint32_t>(kModeSetting) & 0xFF));
    };
    const auto phaseFrames = [&]() {
        return load<uint32_t>(kPhaseFrames + 4 * (call_game<uint32_t>(kPhaseCode) & 0xFF));
    };
    const auto add = [](uint32_t address, uint32_t seconds) {
        store<uint16_t>(address, static_cast<uint16_t>(load<uint16_t>(address) + seconds));
    };

    store<uint32_t>(frame[0], side);
    if (load<uint8_t>(record() + kRecordMode) == kModeNotRecorded) return;
    const uint32_t entry = team_stat_address(load<uint8_t>(record() + kRecordTeam), side);

    {
        const uint32_t frames = phaseFrames();
        store<uint32_t>(frame[0], frames);
        const uint32_t seconds = game_udiv(frames, kFramesPerSecond);
        switch (kind()) {
            case 0:
                store<uint16_t>(kGoalTime, static_cast<uint16_t>(game_udiv(
                                               frames - load<uint32_t>(state() + kStateElapsed), kFramesPerSecond)));
                if (extraTime()) add(kGoalTime, seconds);
                break;
            case 1:
                store<uint16_t>(kGoalTime, static_cast<uint16_t>(seconds));
                if (optionAllowed() && extraTime()) add(kGoalTime, seconds);
                break;
            case 2:
                store<uint16_t>(kGoalTime, static_cast<uint16_t>(game_udiv(
                                               modeFrames() + frames - load<uint32_t>(state() + kStateUsedFrames),
                                               kFramesPerSecond)));
                if (optionAllowed()) add(kGoalTime, seconds);
                if (load<uint32_t>(kExtraTimeFlag) == 1 && extraTime()) {
                    add(kGoalTime,
                        static_cast<uint32_t>(game_div(static_cast<int32_t>(modeFrames()), kFramesPerSecond)));
                }
                break;
            default: break;
        }
    }

    if (load<uint8_t>(entry + kEntryGoals) < kListedGoals) {
        const uint32_t frames = phaseFrames();
        const uint32_t seconds = game_udiv(frames, kFramesPerSecond);
        const auto slot = [&]() { return entry + kEntryGoalTimes + 2 * load<uint8_t>(entry + kEntryGoals); };
        switch (kind()) {
            case 0:
                store<uint16_t>(slot(), static_cast<uint16_t>(game_udiv(
                                            frames - load<uint32_t>(state() + kStateElapsed), kFramesPerSecond)));
                if (extraTime()) add(slot(), seconds);
                break;
            case 1:
                store<uint16_t>(slot(), static_cast<uint16_t>(seconds));
                if (optionAllowed() && extraTime()) add(slot(), seconds);
                break;
            case 2: {
                uint32_t listed;
                {
                    // The slot's address stays pushed while the time is worked out.
                    const PushedWords pushed{slot()};
                    const auto withMode = [&]() {
                        return game_udiv(modeFrames() + frames - load<uint32_t>(state() + kStateUsedFrames),
                                         kFramesPerSecond);
                    };
                    call_game(kModeSetting);
                    // Over the cap the first result is replaced; otherwise the time is computed again.
                    listed = withMode() > kMaxSeconds ? kMaxSeconds : withMode();
                }
                store<uint16_t>(slot(), static_cast<uint16_t>(listed));
                if (optionAllowed()) add(slot(), seconds);
                if (load<uint32_t>(kExtraTimeFlag) == 1 && extraTime()) {
                    int32_t modeSeconds;
                    {
                        const PushedWords pushed{slot()};
                        modeSeconds = game_div(static_cast<int32_t>(modeFrames()), kFramesPerSecond);
                    }
                    add(slot(), static_cast<uint32_t>(modeSeconds));
                }
                break;
            }
            default: break;
        }
    }

    if (load<uint8_t>(entry + kEntryGoals) < kMaxGoals) {
        store<uint8_t>(entry + kEntryGoals, static_cast<uint8_t>(load<int8_t>(entry + kEntryGoals) + 1));
    }
}

// competition_play_bracket_round: plays the bracket round given by the match record's +11 byte
// on the competition record. Round 0 marks every result byte undecided (-2);
// rounds 1 to 3 play each undecided pair of the group of 8, 4 or 2 pairs with
// match_resolve_contest (0 when the first entry wins), clear the loser's
// counter word and move the winner into its place in the next group's pairs.
void play_bracket_round(ContextPointer context, uint32_t recordAddress) {
    constexpr uint32_t kResolveContest = 0x0C10952E;   // match_resolve_contest(record, a, b) -> 0 a wins, 1 b wins
    constexpr uint32_t kRecordRound = 11;              // match record: u8
    constexpr int8_t kUndecided = -2;
    constexpr uint32_t kLastRound = 3;
    using Group = CompetitionRecord::Group;
    const CompetitionRecord record(recordAddress);

    // Saved r8..r13 and pr.
    GuestFrame frame(28);
    const uint8_t round = load<uint8_t>(load<uint32_t>(context.address + 0x0C) + kRecordRound);
    if (round == 0) {
        for (const Group& group : CompetitionRecord::kGroups) {
            for (uint32_t i = 0; i < group.count; ++i) store<int8_t>(recordAddress + group.singles + i, kUndecided);
        }
        return;
    }
    if (round > kLastRound) return;

    const Group& group = CompetitionRecord::kGroups[round - 1];
    const Group& next = CompetitionRecord::kGroups[round];
    for (int32_t i = 0; i < static_cast<int32_t>(group.count); ++i) {
        const uint32_t result = recordAddress + group.singles + static_cast<uint32_t>(i);
        const uint32_t pair = recordAddress + group.pairs + 2 * static_cast<uint32_t>(i);
        if (load<int8_t>(result) == kUndecided) {
            uint32_t winner;
            {
                // The result's address stays pushed across the contest.
                const PushedWords pushed{result};
                winner = call_game<uint32_t>(kResolveContest, recordAddress, static_cast<int32_t>(load<int8_t>(pair)),
                                             static_cast<int32_t>(load<int8_t>(pair + 1)));
            }
            store<uint8_t>(result, static_cast<uint8_t>(winner));
        }
        const int8_t loser = load<int8_t>(result) == 0 ? load<int8_t>(pair + 1) : load<int8_t>(pair);
        store<uint32_t>(record.counters() + 4 * static_cast<uint32_t>(static_cast<int32_t>(loser)), 0);
        const uint32_t place =
            recordAddress + next.pairs + 2 * static_cast<uint32_t>(i / 2) + static_cast<uint32_t>(i % 2);
        store<int8_t>(place, load<int8_t>(pair + static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(result)))));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E894A, team_stat_addr, game::match::team_stat_address)
VS2_GAME_FUNCTION(0x0C0F295C, team_clear_slot_arrays, game::match::clear_slot_arrays)
VS2_GAME_FUNCTION(0x0C108648, team_init_competition_record, game::match::init_competition_record)
VS2_GAME_FUNCTION(0x0C0E8968, team_stat_record_time, game::match::stat_record_time)
VS2_GAME_FUNCTION(0x0C0E85A4, team_stat_record_goal_time, game::match::stat_record_goal_time)
VS2_GAME_FUNCTION(0x0C108D46, competition_play_bracket_round, game::match::play_bracket_round)
