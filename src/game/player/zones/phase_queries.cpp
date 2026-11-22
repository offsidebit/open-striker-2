// Small queries over the match clock, the ball and the player's slot record.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Angle word (1/65536 turn) for a player, chosen from two bytes of the match's queue record (+8, and +125 which
// selects the table) and, when the player's stance is 7, from a global flag. 0x3FFF and 0xBFFF are opposite
// directions; a queue byte of 1 or more switches to the pairs 0x31C7 / 0xCE38 and 0xB1C7 / 0x4E38.
int32_t player_queue_angle(uint32_t player, ContextPointer context) {
    constexpr uint32_t kCtxQueue = 24, kQueueFirst = 8, kQueueNext = 125, kPlayerStance = 205;
    constexpr uint8_t kStanceSeven = 7;
    constexpr uint32_t kGlobalFlag = 0x0C2E677C;
    constexpr int32_t kAngleA = 16383, kAngleB = 49151, kAngleC = 12743, kAngleD = 52792, kAngleE = 45511,
                      kAngleF = 20024;
    const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
    const uint8_t next = load<uint8_t>(queue + kQueueNext);
    const uint8_t first = load<uint8_t>(queue + kQueueFirst);
    if (load<uint8_t>(player + kPlayerStance) == kStanceSeven) {
        if (next == 0) return first == 0 ? kAngleA : kAngleB;
        const bool flag = load<uint32_t>(kGlobalFlag) != 0;
        if (next == 1) return flag ? kAngleB : kAngleA;
        return flag ? kAngleA : kAngleB;
    }
    if (next == 0) return first == 0 ? kAngleA : kAngleB;
    if (next == 1) return first == 0 ? kAngleC : kAngleD;
    return first == 1 ? kAngleE : kAngleF;
}

// 1 when ball_dist_from_point answers 1 for the player or the ball record's lateral value (+16) is more than 4.66
// away from zero, else 0.
int32_t player_ball_in_reach_or_wide(uint32_t player, ContextPointer context) {
    constexpr uint32_t kBallDistFromPoint = 0x0C0F1B50;
    constexpr uint32_t kCtxWorld = 4, kWorldBall = 14488, kBallSide = 16;
    constexpr uint32_t kFrameBytes = 4;  // return address
    const float kSideLimit = float_from_bits(0x40951EB8);  // 4.66
    const GuestFrame frame(kFrameBytes);
    const int32_t closeness = call_game<int32_t>(kBallDistFromPoint, player);
    if (closeness == 1) return 1;
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    return std::fabs(load<float>(ball + kBallSide)) > kSideLimit ? 1 : 0;
}

// Records `value` in a byte table at 0x0C2DB4B4 for the current clock phase (the halfword at +8 of the clock record
// at context +52): phases 7 and 8 use entry 44, phase 6 entry 20, any other phase one of six four-byte entries from
// 24 on, selected by the phase modulo 6.
void player_record_phase_value(uint32_t value, ContextPointer context) {
    constexpr uint32_t kCtxClock = 52, kClockPhase = 8;
    constexpr uint32_t kPhaseTable = 0x0C2DB4B4;
    constexpr int32_t kPhaseA = 7, kPhaseB = 8, kPhaseC = 6;
    constexpr uint32_t kEntryAB = 44, kEntryC = 20, kEntriesFrom = 24, kEntrySize = 4;
    constexpr int32_t kEntryCount = 6;
    const int32_t phase = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase);
    if (phase == kPhaseA || phase == kPhaseB) {
        store<uint8_t>(kPhaseTable + kEntryAB, static_cast<uint8_t>(value));
    } else if (phase == kPhaseC) {
        store<uint8_t>(kPhaseTable + kEntryC, static_cast<uint8_t>(value));
    } else {
        const int32_t again = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase);
        const uint32_t entry = kEntriesFrom + kEntrySize * static_cast<uint32_t>(game_mod(again, kEntryCount));
        store<uint8_t>(kPhaseTable + entry, static_cast<uint8_t>(value));
    }
}

// Mean of the two floats at +836 and +876 of the slot record of the player's linked slot (slot index byte +14), cut
// to a whole number and returned as a float.
float player_slot_mean_extent(uint32_t player, ContextPointer context) {
    constexpr uint32_t kCtxSlotRecords = 76, kPlayerSlot = 14, kExtentA = 836, kExtentB = 876;
    const int32_t slotIndex = load<int8_t>(player + kPlayerSlot);
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * static_cast<uint32_t>(slotIndex));
    const float sum = load<float>(slot + kExtentB) + load<float>(slot + kExtentA);
    return static_cast<float>(static_cast<int32_t>(op_ftrc(sum / 2.0f)));
}

// -(byte at +12 as a signed count) minus 534: a float result.
float player_count_offset(uint32_t player) {
    constexpr uint32_t kPlayerCount = 12;
    const float kBase = -534.0f;
    return -static_cast<float>(load<int8_t>(player + kPlayerCount)) + kBase;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BA760, player_queue_angle, game::player::player_queue_angle)
VS2_GAME_FUNCTION(0x0C0F1B24, player_ball_in_reach_or_wide, game::player::player_ball_in_reach_or_wide)
VS2_GAME_FUNCTION(0x0C113272, player_record_phase_value, game::player::player_record_phase_value)
VS2_GAME_FUNCTION(0x0C0E50E2, player_slot_mean_extent, game::player::player_slot_mean_extent)
VS2_GAME_FUNCTION(0x0C0E5108, player_count_offset, game::player::player_count_offset)
