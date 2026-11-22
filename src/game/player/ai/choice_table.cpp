// Random pick of one of four tables for an AI side record, with a 70% chance of acting at all.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomFunction = refs::kRandomAbs;   // rand_float_abs()

constexpr uint32_t kContextControl = 8;    // word: record whose word +28 is the controlled side
constexpr uint32_t kContextSides = 76;     // words: per-side records, indexed by the AI record's first byte
constexpr uint32_t kContextState = 52;     // word: record whose word +48 must be positive

constexpr uint32_t kSideReady = 120;       // word: non-zero when the side can pick a table
constexpr uint32_t kControlSide = 28;
constexpr uint32_t kStateCounter = 48;

constexpr uint32_t kRecordSide = 0;        // byte: the side index
constexpr uint32_t kRecordTable = 8;       // word: the chosen table
constexpr uint32_t kRecordMark = 12;       // byte: 0 after a pick, -2 when refused

// Four tables per kind of side (kind = non-zero side index): chosen by a random 0..3.
constexpr uint32_t kTablesFirstSide[] = {0x0C12D018, 0x0C12D030, 0x0C12D048, 0x0C12D060};
constexpr uint32_t kTablesOtherSides[] = {0x0C12D0A8, 0x0C12D0C0, 0x0C12D0D8, 0x0C12D0F0};

}  // namespace

// ai_pick_choice_table @0C07F15A: for the controlled side's AI record, picks (random 0..3) one of four tables, keeping it
// with probability 0.7 and when the state counter is positive. On success the record gets the table address at +8
// and mark 0 at +12; any refusal after the side check marks it -2 instead. Sides that are not ready do nothing.
void pick_choice_table(uint32_t record, ContextPointer context) {
    constexpr float kPickScale = 4.0f;
    constexpr float kKeepChance = 0x1.666666p-1f;  // game value 0.699999988 (0x3F333333)
    constexpr int8_t kRefused = -2;

    GuestFrame frame(20);  // three saved registers, saved fr15 and the return address
    const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * load<uint8_t>(record + kRecordSide));
    if (load<uint32_t>(side + kSideReady) == 0) return;

    const uint32_t control = load<uint32_t>(context.address + kContextControl);
    if (load<uint8_t>(record + kRecordSide) != load<uint32_t>(control + kControlSide)) {
        store<int8_t>(record + kRecordMark, kRefused);
        return;
    }
    const bool first_side = load<int8_t>(record + kRecordSide) == 0;
    const uint32_t pick = op_ftrc(call_game<float>(kRandomFunction) * kPickScale);
    uint32_t table = first_side ? kTablesFirstSide[3] : kTablesOtherSides[3];
    if (pick < 3) table = first_side ? kTablesFirstSide[pick] : kTablesOtherSides[pick];

    const bool keep = kKeepChance > call_game<float>(kRandomFunction);
    if (!keep || !(load<int32_t>(load<uint32_t>(context.address + kContextState) + kStateCounter) > 0)) {
        store<int8_t>(record + kRecordMark, kRefused);
        return;
    }
    store<uint32_t>(record + kRecordTable, table);
    store<uint8_t>(record + kRecordMark, 0);
}


// ai_pick_pass_code @0C06249E: decides the pair {code, flag} of bytes written to `result` for `player`, from its side
// record S (the context's side record for the player's slot, +14) and the match phase. `table_owner` is only read
// at +137 (a byte that, when 1, marks the side record's byte +23).
//   * S word +36 zero: {0, 1}.
//   * Otherwise, unless the match phase (halfword +16 of the context's +52 record) is 2: {0, 0}.
//   * Phase 2 and the player beyond |x| 51.8: {5, slot != 0}.
//   * Phase 2 otherwise: S word +40 zero picks a random code 4..6 (or S byte +68 when the player's role says so),
//     non-zero picks 1/2/8 by S byte +35 and the sign of two match halfwords.
void pick_pass_code(uint32_t table_owner, uint32_t player, uint32_t result, ContextPointer context) {
    constexpr uint32_t kContextSides = 84;
    constexpr uint32_t kContextState = 52;
    constexpr uint32_t kContextRoles = 12;
    constexpr uint32_t kSideEnabled = 36;
    constexpr uint32_t kSideMatch = 4;
    constexpr uint32_t kSideMode = 40;
    constexpr uint32_t kSideStored = 68;
    constexpr uint32_t kSideKind = 35;
    constexpr uint32_t kSideTrigger = 64;
    constexpr uint32_t kSideMark = 23;
    constexpr uint32_t kPlayerSlot = 14;
    constexpr uint32_t kPlayerX = 1136;
    constexpr uint32_t kMatchHalfA = 244, kMatchHalfB = 540;
    constexpr uint32_t kRoleRows = 36, kRoleRowSize = 36, kRoleFlag = 24;
    constexpr uint32_t kOwnerFlag = 137;
    constexpr float kEdge = 0x1.9e6666p+5f;   // 51.8 (0x424F3333)
    constexpr float kRandomRange = 3.0f;
    constexpr int8_t kCodeEdge = 5, kCodeBase = 4, kCodeOne = 1, kCodeFirst = 2, kCodeSecond = 8;
    constexpr uint8_t kStoredSpecial = 5;
    constexpr int16_t kPhaseTwo = 2;

    GuestFrame frame(20);  // four saved registers and the return address
    const int32_t slot = load<int8_t>(player + kPlayerSlot);
    const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * static_cast<uint32_t>(slot));
    const auto put = [&](int8_t code, int8_t flag) {
        store<int8_t>(result, code);
        store<int8_t>(result + 1, flag);
    };
    if (load<uint32_t>(side + kSideEnabled) == 0) {
        put(0, 1);
        return;
    }
    const bool beyond = std::fabs(load<float>(player + kPlayerX)) > kEdge;
    if (load<int16_t>(load<uint32_t>(context.address + kContextState) + 16) != kPhaseTwo) {
        put(0, 0);
        return;
    }
    if (beyond) {
        store<int8_t>(result, kCodeEdge);
        store<int8_t>(result + 1, load<int8_t>(player + kPlayerSlot) != 0 ? 1 : 0);
        return;
    }
    if (load<uint32_t>(side + kSideMode) == 0) {
        const int32_t stored = load<int8_t>(side + kSideStored);
        const uint32_t roles = load<uint32_t>(context.address + kContextRoles) + kRoleRows;
        const uint32_t role_row = roles + kRoleRowSize * static_cast<uint32_t>(slot);
        if (load<int8_t>(role_row + kRoleFlag) == 0 || (static_cast<uint32_t>(stored) & 0xFF) == kStoredSpecial) {
            const uint32_t draw = op_ftrc(call_game<float>(kRandomFunction) * kRandomRange);
            store<int8_t>(result, static_cast<int8_t>(draw + kCodeBase));
            store<int8_t>(result + 1, load<int8_t>(player + kPlayerSlot) != 0 ? 1 : 0);
        } else {
            put(static_cast<int8_t>(stored), 0);
        }
        return;
    }
    const uint32_t match = load<uint32_t>(side + kSideMatch);
    const int16_t span = static_cast<int16_t>(load<int16_t>(match + kMatchHalfB) - load<int16_t>(match + kMatchHalfA));
    const int8_t away = span >= 0 ? kCodeFirst : kCodeSecond;
    switch (load<uint8_t>(side + kSideKind)) {
    case 0:
        put(kCodeOne, 0);
        break;
    case 1:
        put(kCodeOne, 1);
        break;
    case 2:
        put(away, 0);
        break;
    case 3:
        put(away, 1);
        break;
    default:
        break;
    }
    if (load<uint8_t>(table_owner + kOwnerFlag) == 1 && load<uint32_t>(side + kSideTrigger) != 0) {
        store<uint8_t>(side + kSideMark, 1);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07F15A, ai_pick_choice_table, game::player::pick_choice_table)
VS2_GAME_FUNCTION(0x0C06249E, ai_pick_pass_code, game::player::pick_pass_code)
