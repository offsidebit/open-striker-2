// Pose masks: per-team pose flag rows tested against the match-wide flag word. The rows are 44 bytes each; the words at
// +28, +32, +36 and +40 are the four masks the code tests.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPoseRowTable = 0x0C192EC8;  // 44-byte rows indexed by a team entry's first word
constexpr uint32_t kPoseRowSize = 44;
constexpr uint32_t kCtxTeamTable = 92;          // inline array of team entry pointers, indexed by team slot
constexpr uint32_t kCtxFlags = 64;              // word: match-wide pose flags

}  // namespace

// Classifies the match flags against the pose rows of team slot `slot` (a signed byte): the first combination of two
// row masks that the flags both hit gives a result code 1..8 (0 when none) and a limit word stored at `out` (nothing
// is stored for 0). Combinations tried in order: (+32 and +40) 2, (+32 and +36) 8, (+28 and +40) 4,
// (+28 and +36) 6, +32 alone 1, +28 alone 5, +40 alone 3, +36 alone 7.
int32_t classify_pose_flags(uint32_t slot, uint32_t out, ContextPointer context) {
    constexpr uint32_t kMaskA = 28, kMaskB = 32, kMaskC = 36, kMaskD = 40;
    const uint32_t slotIndex = static_cast<uint32_t>(static_cast<int8_t>(slot));
    const uint32_t entryAddress = context.address + kCtxTeamTable + 4 * slotIndex;
    const uint32_t entry = load<uint32_t>(entryAddress);
    const uint32_t flags = load<uint32_t>(context.address + kCtxFlags);
    // The row of the entry, re-read for every test as the original does.
    const auto hits = [&](uint32_t offset) {
        const uint32_t row = kPoseRowTable + load<uint32_t>(entry) * kPoseRowSize;
        return (load<uint32_t>(row + offset) & flags) != 0;
    };
    const auto finish = [&](uint32_t value, int32_t code) {
        store<uint32_t>(out, value);
        return code;
    };

    if (hits(kMaskB) && hits(kMaskD)) return finish(40959, 2);
    if (hits(kMaskB) && hits(kMaskC)) return finish(24575, 8);
    if (hits(kMaskA) && hits(kMaskD)) return finish(57343, 4);
    if (hits(kMaskA) && hits(kMaskC)) return finish(8191, 6);
    if (hits(kMaskB)) return finish(32767, 1);
    if (hits(kMaskA)) return finish(0, 5);
    if (hits(kMaskD)) return finish(49151, 3);
    if (hits(kMaskC)) return finish(16383, 7);
    return 0;
}

// Pose bookkeeping of a pose record (`record`, its team slot at +12): sets the flag byte at +101, derives from the
// team's pose row the limit word at +52 (and clears the flag again when the row offers nothing), and, for teams whose
// word at +784 is 2 or more and whose row is touched by one of the two match flag words, clears the context's word at
// +284 of the record it points to when that word is 1.
void update_pose_limit(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordTeamSlot = 12, kRecordLimit = 52, kRecordFlag = 101;
    constexpr uint32_t kMaskA = 28, kMaskB = 32, kMaskC = 36, kMaskD = 40;
    constexpr uint32_t kCtxFlagsB = 68, kCtxFlagsC = 72, kCtxRecord = 20;
    constexpr uint32_t kRecordWord = 284;
    constexpr uint32_t kTeamCount = 784;
    constexpr uint32_t kLimitB_D = 40959, kLimitB_C = 24575, kLimitB = 32767;
    constexpr uint32_t kLimitA_D = 57343, kLimitA_C = 8191, kLimitD = 49151, kLimitC = 16383;

    const MatchContext ctx(context);
    const int32_t slot = load<int8_t>(record + kRecordTeamSlot);
    const uint32_t team = ctx.team(slot);
    const uint32_t entry = load<uint32_t>(context.address + kCtxTeamTable + 4 * static_cast<uint32_t>(slot));
    store<uint8_t>(record + kRecordFlag, 1);
    const uint32_t flags = load<uint32_t>(context.address + kCtxFlags);
    const auto row_word = [&](uint32_t offset) {
        return load<uint32_t>(kPoseRowTable + load<uint32_t>(entry) * kPoseRowSize + offset);
    };
    const auto hits = [&](uint32_t offset) { return (row_word(offset) & flags) != 0; };

    if (hits(kMaskB)) {
        if (hits(kMaskD)) {
            store<uint32_t>(record + kRecordLimit, kLimitB_D);
        } else if (hits(kMaskC)) {
            store<uint32_t>(record + kRecordLimit, kLimitB_C);
        } else {
            store<uint32_t>(record + kRecordLimit, kLimitB);
        }
    } else if (hits(kMaskA)) {
        if (hits(kMaskD)) {
            store<uint32_t>(record + kRecordLimit, kLimitA_D);
        } else if (hits(kMaskC)) {
            store<uint32_t>(record + kRecordLimit, kLimitA_C);
        } else {
            store<uint32_t>(record + kRecordLimit, 0);
        }
    } else if (hits(kMaskD)) {
        store<uint32_t>(record + kRecordLimit, kLimitD);
    } else if (hits(kMaskC)) {
        store<uint32_t>(record + kRecordLimit, kLimitC);
    } else {
        store<uint8_t>(record + kRecordFlag, 0);
    }

    if (load<uint32_t>(team + kTeamCount) < 2) return;
    const uint32_t flagsB = load<uint32_t>(context.address + kCtxFlagsB);
    const uint32_t flagsC = load<uint32_t>(context.address + kCtxFlagsC);
    bool touched = false;
    for (const uint32_t offset : {kMaskB, kMaskA, kMaskD, kMaskC}) {
        if ((row_word(offset) & flagsB) != 0 || (row_word(offset) & flagsC) != 0) touched = true;
    }
    if (!touched) return;
    const uint32_t other = load<uint32_t>(context.address + kCtxRecord);
    if (load<uint32_t>(other + kRecordWord) == 1) store<uint32_t>(other + kRecordWord, 0);
}

// State step of a pose record (`record`; fields: +4 word, +12 s8 team slot, +28 word current state (2, 3 or 4), +32
// word latched state, +36 word countdown, +48 word frames spent in the state, +104 s8 flag, +765 and +766 u8 codes).
// Which of the states 2/3/4 the record enters depends on pose-row masks of its team against the match flag words
// (context +60/+68), its team's word at +948 (< 60), the world bytes at +14680/+14681 and the record the context
// keeps at +16. The countdown is reloaded (20, 30 or 50 frames), set to 1, or runs down.
void step_pose_state(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordOther = 4, kRecordSlot = 12, kRecordState = 28, kRecordLatched = 32;
    constexpr uint32_t kRecordCountdown = 36, kRecordStable = 48, kRecordFlag = 104, kRecordCodeA = 765,
                       kRecordCodeB = 766;
    constexpr uint32_t kCtxOther = 16, kCtxGate = 52, kCtxFlagsB = 68, kCtxFlagsC = 60, kCtxWorld = 4;
    constexpr uint32_t kRowEight = 8, kRowTwelve = 12, kRowSixteen = 16;  // masks tested in the pose row
    constexpr uint32_t kTeamLevel = 948;
    constexpr int32_t kTeamLevelLimit = 60;
    constexpr uint32_t kWorldFlagA = 14680, kWorldFlagB = 14681;
    constexpr uint32_t kReloadA = 20, kReloadB = 30, kReloadC = 50;

    const MatchContext ctx(context);
    const int32_t slot = load<int8_t>(record + kRecordSlot);
    const uint32_t entry = load<uint32_t>(context.address + kCtxTeamTable + 4 * static_cast<uint32_t>(slot));
    const uint32_t other = load<uint32_t>(context.address + kCtxOther);
    const uint8_t otherByte = static_cast<uint8_t>(load<uint32_t>(other));
    const uint32_t gate = load<uint32_t>(context.address + kCtxGate);
    const auto row_word = [&](uint32_t offset) {
        return load<uint32_t>(kPoseRowTable + load<uint32_t>(entry) * kPoseRowSize + offset);
    };
    const auto world_byte = [&](uint32_t offset) {
        return load<int8_t>(load<uint32_t>(context.address + kCtxWorld) + offset);
    };
    // Counts the frames spent in `state` and records it as the current and latched state.
    const auto enter_state = [&](uint32_t state) {
        if (load<uint32_t>(record + kRecordState) == state) {
            store<uint32_t>(record + kRecordStable, load<uint32_t>(record + kRecordStable) + 1);
        } else {
            store<uint32_t>(record + kRecordStable, 0);
        }
        store<uint32_t>(record + kRecordLatched, state);
        store<uint32_t>(record + kRecordState, state);
    };
    // The countdown for states 3 and 2/4: runs down while positive.
    const auto count_down = [&]() {
        if (static_cast<int32_t>(load<uint32_t>(record + kRecordCountdown)) <= 0) return;
        store<uint32_t>(record + kRecordStable, load<uint32_t>(record + kRecordStable) + 1);
        store<uint32_t>(record + kRecordCountdown, load<uint32_t>(record + kRecordCountdown) - 1);
    };
    const auto code_selects = [&]() {
        const uint32_t a = load<uint8_t>(record + kRecordCodeA);
        if (a >= 9 && a <= 14) return true;
        const uint32_t b = load<uint8_t>(record + kRecordCodeB);
        return b == 2 || b == 3 || b == 6 || b == 10 || b == 7;
    };

    if (load<int8_t>(gate) != 0) {
        store<uint32_t>(record + kRecordStable, 0);
        return;
    }

    if (load<int8_t>(record + kRecordFlag) == 0) {
        bool stateThree = false;
        if (otherByte == 0) {
            if ((row_word(kRowTwelve) & load<uint32_t>(context.address + kCtxFlagsB)) != 0) {
                stateThree = true;
            } else if ((row_word(kRowTwelve) & load<uint32_t>(context.address + kCtxFlagsC)) != 0) {
                const uint32_t team = ctx.team(slot);
                if (static_cast<int32_t>(load<uint32_t>(team + kTeamLevel)) < kTeamLevelLimit &&
                    world_byte(kWorldFlagA) == 0 && world_byte(kWorldFlagB) == 0) {
                    stateThree = true;
                }
            }
        }
        if (!stateThree && otherByte == 1 &&
            load<uint32_t>(other + 16) == load<uint32_t>(record + kRecordOther)) {
            stateThree = true;
        }
        if (stateThree) {
            enter_state(3);
            if (world_byte(kWorldFlagA) == 1) {
                if ((row_word(kRowTwelve) & load<uint32_t>(context.address + kCtxFlagsB)) != 0) {
                    store<uint32_t>(record + kRecordCountdown, kReloadA);
                } else if (static_cast<int32_t>(load<uint32_t>(record + kRecordCountdown)) > 0) {
                    store<uint32_t>(record + kRecordCountdown, load<uint32_t>(record + kRecordCountdown) - 1);
                } else {
                    store<uint32_t>(record + kRecordCountdown, 0);
                }
            } else {
                store<uint32_t>(record + kRecordCountdown, 1);
            }
            return;
        }
    }

    // States 4 and 2 (the generic part).
    const uint32_t flagsB = load<uint32_t>(context.address + kCtxFlagsB);
    if ((row_word(kRowSixteen) & flagsB) != 0) {
        enter_state(4);
        store<uint32_t>(record + kRecordCountdown, code_selects() ? kReloadC : kReloadB);
        return;
    }
    const bool second = (row_word(kRowEight) & flagsB) != 0 ||
                        ((row_word(kRowTwelve) & flagsB) != 0 && load<int8_t>(record + kRecordFlag) == 1 &&
                         load<int16_t>(gate + 16) != 7);
    if (second) {
        enter_state(2);
        store<uint32_t>(record + kRecordCountdown, code_selects() ? kReloadC : kReloadB);
        return;
    }
    count_down();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E16C0, player_classify_pose_flags, game::player::classify_pose_flags)
VS2_GAME_FUNCTION(0x0C0E68FE, player_update_pose_limit, game::player::update_pose_limit)
VS2_GAME_FUNCTION(0x0C0E6EB4, player_step_pose_state, game::player::step_pose_state)
