// match_side_can_score: whether a side is in a position to score, as the restart
// logic sees it (callers: the resume check 0C0C1244 and 0C0C6FE0).
//
// The side to test comes from a 2-bit field of the current replay record
// (0C29E1AA + 120 * 0C29E15A, bits 10..11 of its first halfword) or, outside
// stage 10 / mode 3 / phase 15, from the sign of the ball record's float at
// +14720. Each side counts as threatening when its team's entry in the table
// at 0C192EC8 (44 bytes, indexed by the team's first word) has one of the
// context's mask bits (+68) in its words +8, +12 or +16. In the main attract
// configuration (flag 0x20 of 0C2DB4C9, mode 2, phase 11) a positive goal
// score that is clear to score raises 0C349F17 and makes the result 0.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {

int32_t side_can_score(ContextPointer context) {
    constexpr uint32_t kRecordIndex = 0x0C29E15A;     // u8
    constexpr uint32_t kRecords = 0x0C29E1AA, kRecordSize = 120;
    constexpr uint32_t kSideField = 0x0402;           // bits 10..11 of the halfword
    constexpr uint32_t kTeamTable = 0x0C192EC8, kTeamEntrySize = 44;
    constexpr uint32_t kSuppress = 0x0C345FA7;        // s8
    constexpr uint32_t kConfigFlags = 0x0C2DB4C9;     // u8, bit 0x20
    constexpr uint32_t kGoalPoints = 0x0C2E4878;      // s32
    constexpr uint32_t kRestartFlag = 0x0C29E16E;     // s8
    constexpr uint32_t kScoreRaised = 0x0C349F17;     // u8
    constexpr uint32_t kClearToScore = 0x0C0ACD7C;    // goal_is_clear_to_score()
    constexpr uint32_t kBallRecord = 0x04, kBallSide = 14720;
    constexpr uint32_t kModeRecord = 0x08, kModeWord = 112;
    constexpr uint32_t kMask = 68, kTeams = 92;
    constexpr int32_t kNoSide = -2;
    const SavedMacl savedMacl;    // the original saves and restores MACL around its multiplies
    GuestFrame frame(32);         // r13, r12, r11, pr, macl and 12 bytes of locals

    const MatchRecord record(context);
    const uint32_t recordIndex = load<uint8_t>(kRecordIndex);
    const bool firstTaken = load<uint8_t>(record.slot_at(0) + 0x18) != 0;
    const bool secondTaken = load<uint8_t>(record.slot_at(1) + 0x18) != 0;
    int32_t side = static_cast<int32_t>(bitfield_extract_s16(kRecords + kRecordSize * recordIndex, kSideField));

    const uint32_t state = MatchContext(context).match_state();
    if (load<int16_t>(state + 0x12) != 10 &&
        load<int32_t>(load<uint32_t>(context.address + kModeRecord) + kModeWord) != 3 &&
        load<int16_t>(state + 0x10) != 15) {
        side = 0.0f > load<float>(load<uint32_t>(context.address + kBallRecord) + kBallSide) ? 1 : 0;
    }

    const uint32_t mask = load<uint32_t>(context.address + kMask);
    const auto threatening = [mask](uint32_t team) {
        const uint32_t entry = kTeamTable + kTeamEntrySize * load<uint32_t>(team);
        return (load<uint32_t>(entry + 8) & mask) != 0 || (load<uint32_t>(entry + 12) & mask) != 0 ||
               (load<uint32_t>(entry + 16) & mask) != 0;
    };
    const bool firstThreat = threatening(load<uint32_t>(context.address + kTeams));
    const bool secondThreat = threatening(load<uint32_t>(context.address + kTeams + 4));

    bool result;
    if (firstTaken && secondTaken && side != kNoSide) {
        // Both sides taken: the tested side must be the threatening one.
        result = (side == 0 && firstThreat) || (side == 1 && secondThreat);
    } else if (firstTaken && firstThreat) {
        result = true;
    } else {
        result = secondTaken && secondThreat;
    }

    if (load<int8_t>(kSuppress) != 0) return 0;
    if ((load<uint8_t>(kConfigFlags) & 0x20) == 0) return result;
    if (load<int16_t>(state + 0x0A) != 2 || load<int16_t>(MatchContext(context).match_state() + 0x10) != 11) {
        return result;
    }
    if (!result) return 0;
    if (call_game<uint32_t>(kClearToScore) != 0) return 1;
    if (!(load<int32_t>(kGoalPoints) > 0)) return 1;
    if (load<int8_t>(kRestartFlag) != 0) return 1;
    store<uint8_t>(kScoreRaised, 1);
    return 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D1DA0, match_side_can_score, game::match::side_can_score)
