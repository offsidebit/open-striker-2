// Filling a candidate lane action: the lanes allowed by the action mode's table are weighted, sorted by weight and
// cut to a length set by the AI record, then ai_find_lane_mate looks for a team-mate along them.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTargetWeight = 0x0C07DFE0;   // ai_target_weight(ai, player, angle) -> weight, negative to reject
constexpr uint32_t kTableRowValue = 0x0C07E2AA;  // ai_table_row_value(ai, row, column, mode) -> byte
constexpr uint32_t kFindLaneMate = 0x0C07E326;   // ai_find_lane_mate(ai, player, -, lanes) -> non-zero when found
constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1)

// The lane list ai_find_lane_mate walks: (lane, weight) byte pairs, ended by a lane of 200.
constexpr uint32_t kLaneList = 0x0C2C0308;
constexpr uint32_t kLaneListEnd = 0x0C2C0324;    // the 14 pairs cleared first
constexpr uint8_t kListEnd = 200;

// Mode tables: 5-byte entries (lane, weight for mode 0, weight for other modes, -, -), ended by a lane of 200.
constexpr uint32_t kModeThreeLanes = 0x0C12C5AD;
constexpr uint32_t kModeFourLanes = 0x0C12C5C6;
constexpr uint32_t kZoneLaneTables = 0x0C12C604;  // pointers, 4 zones per row of the AI record's byte +178
constexpr uint32_t kLaneEntryBytes = 5;
constexpr uint32_t kLaneAngles = 0x0C12C214;      // u16 angle per lane, 28 bytes per team slot
constexpr uint32_t kLaneAngleRow = 28;
constexpr uint32_t kModeLaneSets = 0x0C12C8E4;    // word per mode: the lane entries handed to ai_find_lane_mate

// AI record (the first argument).
constexpr uint32_t kAiRowValue = 0x00;     // byte: receives ai_table_row_value's result
constexpr uint32_t kAiKind = 0x01;         // u8: picks the base list length
constexpr uint32_t kAiAngleWord = 0x08;    // word: receives the low half of +0x1C
constexpr uint32_t kAiChosenAngle = 0x1C;  // word, set by ai_find_lane_mate
constexpr uint32_t kAiLengthBias = 0x2E;   // s8: added to the list length, -1 for none

// Player record (the second argument).
constexpr uint32_t kPlayerSlot = 0x0C;      // s8
constexpr uint32_t kPlayerTeamSlot = 0x0E;  // s8
constexpr uint32_t kPlayerFlags = 0x53;     // byte: bit 7 limits the random roll
constexpr uint32_t kPlayerZ = 0x478;
constexpr uint32_t kPlayerAi = 0xD00;       // word: the player's AI block
constexpr uint32_t kAiBlockRow = 0xB2;      // byte of that block: row of the zone lane tables

constexpr uint32_t kStateSlot = 0x3C;       // word of the match state record: the slot allowed without the flag

constexpr uint8_t kFlaggedRollLimit = 30;
constexpr float kRollScale = 100.0f;
constexpr float kZoneEdge = 0x1.419998p+4f;   // the game's 20.1 (0x41A0CCCC)
constexpr int32_t kMaxListLength = 12;

// Which quarter of the pitch's width the player stands in: 0 at or below -20.1 (also for NaN), 3 beyond 20.1,
// 2 above the centre line, 1 otherwise.
uint8_t width_zone(uint32_t player) {
    if (!(load<float>(player + kPlayerZ) > -kZoneEdge)) return 0;
    if (load<float>(player + kPlayerZ) > kZoneEdge) return 3;
    if (load<float>(player + kPlayerZ) > 0.0f) return 2;
    return 1;
}

uint32_t list_entry(uint32_t index) { return kLaneList + 2 * index; }

}  // namespace

// Fills the lane list for the AI record `ai` of `player` in action mode `mode` and searches it for a team-mate.
// Players with flag bit 7 give up when the random roll (0..99) is above 30; without `anySlot` only the slot named by
// the match state may act. Returns 1 when ai_find_lane_mate found a mate (then the record's angle word and row
// value are set), else 0.
int32_t fill_lane_action_record(uint32_t ai, uint32_t player, uint32_t mode, uint32_t anySlot, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 72;   // r8..r13, pr, macl and 40 bytes of locals
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint8_t modeByte = static_cast<uint8_t>(mode);
    const int8_t row = load<int8_t>(load<uint32_t>(player + kPlayerAi) + kAiBlockRow);
    uint8_t zone = 0;

    const int32_t roll = op_ftrc(call_game<float>(kRandomAbs) * kRollScale);
    if ((load<int8_t>(player + kPlayerFlags) & 0x80) != 0 && static_cast<uint8_t>(roll) > kFlaggedRollLimit) return 0;
    if (anySlot == 0 && load<uint32_t>(MatchContext(context).state() + kStateSlot) !=
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)))) {
        return 0;
    }

    for (uint32_t entry = kLaneList; entry < kLaneListEnd; entry += 2) {
        store<uint8_t>(entry, 0);
        store<uint8_t>(entry + 1, 0);
    }

    uint32_t lanes;
    if (modeByte == 3) {
        lanes = kModeThreeLanes;
    } else if (modeByte == 4) {
        lanes = kModeFourLanes;
    } else {
        zone = width_zone(player);
        lanes = load<uint32_t>(kZoneLaneTables + 16 * static_cast<uint8_t>(row) + 4 * zone);
    }

    // Every lane of the table with a weight for this mode that ai_target_weight accepts, with the sum of both.
    uint8_t count = 0;
    for (; load<uint8_t>(lanes) != kListEnd; lanes += kLaneEntryBytes) {
        const int8_t weight = load<int8_t>(lanes + (modeByte == 0 ? 1 : 2));
        if (static_cast<uint8_t>(weight) == 0) continue;
        const uint32_t teamSlot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot)));
        const uint32_t angleRow = static_cast<uint32_t>(multiply_s16(teamSlot, kLaneAngleRow));
        const uint32_t angle = load<uint16_t>(kLaneAngles + angleRow + 2 * static_cast<uint32_t>(load<uint8_t>(lanes)));
        const int32_t bonus = call_game<int32_t>(kTargetWeight, ai, player, angle);
        if (static_cast<int8_t>(bonus) < 0) continue;
        store<int8_t>(list_entry(count), load<int8_t>(lanes));
        store<uint8_t>(list_entry(count) + 1, static_cast<uint8_t>(weight + bonus));
        ++count;
    }
    store<uint8_t>(list_entry(count), kListEnd);

    // Sorted by weight, highest first, comparing the sign-extended bytes unsigned. The game's bounds leave the last
    // entry out of the sort.
    const int32_t sortEnd = static_cast<int32_t>(count) - 1;
    for (int32_t i = 0; i < static_cast<int32_t>(count) - 2; ++i) {
        for (int32_t j = i + 1; j < sortEnd; ++j) {
            const uint32_t a = list_entry(static_cast<uint32_t>(i)), b = list_entry(static_cast<uint32_t>(j));
            if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(a + 1))) >=
                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(b + 1)))) {
                continue;
            }
            const int8_t lane = load<int8_t>(a);
            store<int8_t>(a, load<int8_t>(b));
            store<int8_t>(b, lane);
            const int8_t weight = load<int8_t>(a + 1);
            store<int8_t>(a + 1, load<int8_t>(b + 1));
            store<int8_t>(b + 1, weight);
        }
    }

    // The list keeps length + 1 entries: 3, 4 or 5 by the record's kind, plus its bias, within 0..12.
    const uint8_t kind = load<uint8_t>(ai + kAiKind);
    uint8_t length = kind == 0 || kind == 1 ? 3 : kind == 2 || kind == 3 ? 4 : 5;
    if (load<int8_t>(ai + kAiLengthBias) != -1) {
        const int32_t biased = static_cast<int32_t>(length) + load<int8_t>(ai + kAiLengthBias);
        length = biased < 0 ? 0 : biased > kMaxListLength ? kMaxListLength : static_cast<uint8_t>(biased);
    }
    store<uint8_t>(list_entry(length) + 2, kListEnd);

    const uint32_t laneSet = load<uint32_t>(kModeLaneSets + 4 * static_cast<uint32_t>(modeByte));
    const uint32_t signedMode = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(modeByte)));
    if (call_game<int32_t>(kFindLaneMate, ai, player, signedMode, laneSet) == 0) return 0;
    store<uint32_t>(ai + kAiAngleWord, load<uint32_t>(ai + kAiChosenAngle) & 0xFFFF);
    const PushedWords pushed{anySlot};   // pushed for the call; ai_table_row_value does not read it
    const int32_t value = call_game<int32_t>(kTableRowValue, ai, static_cast<uint32_t>(static_cast<int32_t>(row)),
                                             static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(zone))),
                                             signedMode);
    store<uint8_t>(ai + kAiRowValue, static_cast<uint8_t>(value));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07DD00, ai_fill_lane_action_record, game::player::fill_lane_action_record)
