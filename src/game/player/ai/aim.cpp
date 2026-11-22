// Aim and action-selection helpers of the player AI. Several read the caller's "current object" (r14) as a
// ContextPointer, with its fields named by offset only.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = Player::kTeamPointer;
constexpr uint32_t kScanZoneFunction = refs::kScanZone;
constexpr uint32_t kRandomFunction = refs::kRandomAbs;
constexpr uint32_t kSnapPrepareFunction = 0x0C07BE44;
constexpr uint32_t kObjectTypeOffset = 0x11;

}  // namespace

// Chooses a selector byte (written to `outSelector`) and a table address (to `outTable`) for the caller. Any mode
// but 1 gives selector 6 and the table at 0x0C12B964. Mode 1 gives selector 1 (table 0x0C12B7A8) when the context's
// byte at +0x3958 of its +4 record is 0, or when the +8 record's word at +0xCC names this player (byte +0x0C) and the
// byte at +0x7D of the +0x14 record is at most 3; otherwise selector 2 (table 0x0C12B7C0).
void pick_selector_table(uint32_t player, uint32_t mode, uint32_t outSelector, uint32_t outTable,
                         ContextPointer context) {
    constexpr uint32_t kTableA = 0x0C12B7A8;
    constexpr uint32_t kTableB = 0x0C12B7C0;
    constexpr uint32_t kTableOther = 0x0C12B964;
    const uint32_t level = load<uint8_t>(load<uint32_t>(context.address + 20) + 125);
    if ((mode & 0xFF) != 1) {
        store<uint8_t>(outSelector, 6);
        store<uint32_t>(outTable, kTableOther);
        return;
    }
    bool first = false;
    if (load<uint8_t>(load<uint32_t>(context.address + 4) + 14680) == 0) {
        first = true;
    } else if (load<uint32_t>(load<uint32_t>(context.address + 8) + 204) ==
               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 12)))) {
        first = level <= 3;
    }
    if (first) {
        store<uint8_t>(outSelector, 1);
        store<uint32_t>(outTable, kTableA);
    } else {
        store<uint8_t>(outSelector, 2);
        store<uint32_t>(outTable, kTableB);
    }
}

// Snaps the player's heading toward the target the prepare step has just updated: the target angle (word at +4 of
// the record at +0x428) is moved one step (+/-0x1000 by its sign), masked to 0xE000, and stored as the team record's
// angle (+0x34) with its flag byte (+0x65) set.
void snap_heading(uint32_t player) {
    GuestFrame frame(12);  // saved r12, r13 and pr
    const uint32_t descriptor = load<uint32_t>(player);
    call_game<void>(kSnapPrepareFunction, load<uint32_t>(player + 1064), descriptor);
    const uint32_t target = load<uint32_t>(player + 1064);
    const uint32_t angle = load<uint32_t>(target + 4);
    const uint32_t team = load<uint32_t>(descriptor + 3328);
    const uint32_t step = static_cast<int32_t>(angle) >= 0 ? 0x1000u : 0xFFFFF000u;
    const uint32_t snapped = ((step + angle) & 0xE000) & 0xFFFF;
    store<uint32_t>(team + 52, snapped);
    store<uint8_t>(team + 101, 1);
}

// Keeps the aim offset kept in the context's +0x18 record (signed 16-bit words at +0x3C..+0x42: current, base,
// upper and lower limits) within its limits. Returns 2 or 3 when it had to move the value to base + lower / base +
// upper, 0 when the context's +0x10 word is set and the player's byte +0x89 is 13 or 15, else 1.
int32_t clamp_aim_offset(uint32_t player, ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 24);
    const uint32_t base = load<uint16_t>(record + 62);
    const int32_t current = load<int16_t>(record + 60);
    const int32_t baseSigned = load<int16_t>(record + 62);
    const int32_t upper = load<int16_t>(record + 64);
    const int32_t lower = load<int16_t>(record + 66);
    const int32_t offset = static_cast<int16_t>(current - baseSigned);
    if (offset < lower) {
        store<uint16_t>(load<uint32_t>(context.address + 24) + 60, static_cast<uint16_t>(base + lower));
        return 2;
    }
    if (offset > upper) {
        store<uint16_t>(load<uint32_t>(context.address + 24) + 60, static_cast<uint16_t>(base + upper));
        return 3;
    }
    if (load<uint32_t>(load<uint32_t>(context.address + 16)) != 0) {
        const uint8_t state = Player(player).byte_0x89();
        if (state == 13 || state == 15) return 0;
    }
    return 1;
}

// Chance roll for an action: needs the byte at +0x3958 of the context's +4 record to be non-zero and none of the
// bits 2..4 in the team record's word at +0xB4. It then rolls a random 0..100 (low byte) and succeeds when that
// exceeds 20 - 5 * the byte at `progress`. On success writes 4 (team byte +0xB2 is 3) or 3 (it is 1 or 2) to `out` and
// returns 1; every other case returns 0.
int32_t roll_action(uint32_t progress, uint32_t player, uint32_t out, ContextPointer context) {
    GuestFrame frame(16);  // saved r13 and pr, two locals
    constexpr float kScale = 100.0f;
    const uint32_t team = load<uint32_t>(player + kTeamPointer);
    if (load<uint8_t>(load<uint32_t>(context.address + 4) + 14680) == 0) return 0;
    if ((load<uint32_t>(team + 180) & 0x1C) != 0) return 0;
    const float random = call_game<float>(kRandomFunction);
    const int32_t threshold = 20 - 5 * static_cast<int32_t>(load<uint8_t>(progress));
    const int32_t roll = static_cast<int32_t>(op_ftrc(random * kScale) & 0xFF);
    if (!(roll > threshold)) return 0;
    switch (load<int8_t>(team + 178)) {
        case 3:
            store<uint8_t>(out, 4);
            return 1;
        case 2:
        case 1:
            store<uint8_t>(out, 3);
            return 1;
        default:
            return 0;
    }
}

// Whether a candidate qualifies: the player's state byte (+0xC7) is one of 74..76, 113, 114, the record's first byte is
// 4, 5 or 6, no player is found in the zone (when the context's table entry byte +0x11 is 49), and the team
// record's float at +0xFC exceeds 10. Sibling of chase_allowed.
int32_t candidate_qualifies(uint32_t player, uint32_t other, uint32_t record, ContextPointer context) {
    GuestFrame frame(12);  // saved pr, two locals
    constexpr float kFar = 2.5f;
    constexpr float kNear = 1.5f;
    constexpr float kThreshold = 10.0f;
    const uint32_t team = load<uint32_t>(other + kTeamPointer);
    switch (Player(player).byte_0xc7()) {
        case 74: case 75: case 76: case 113: case 114: break;
        default: return 0;
    }
    switch (load<uint8_t>(record)) {
        case 4: case 5: case 6: break;
        default: return 0;
    }
    const uint32_t table = load<uint32_t>(load<uint32_t>(context.address + 4) + 15496);
    if (load<uint8_t>(table + kObjectTypeOffset) == 49) {
        if (call_game<int32_t>(kScanZoneFunction, other, other, record, kFar, kNear) == 1) return 0;
    }
    return load<float>(team + 252) > kThreshold ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05D23A, ai_pick_selector_table, game::player::pick_selector_table)
VS2_GAME_FUNCTION(0x0C07BE24, ai_snap_heading_step, game::player::snap_heading)
VS2_GAME_FUNCTION(0x0C0674FC, ai_clamp_aim_offset, game::player::clamp_aim_offset)
VS2_GAME_FUNCTION(0x0C07BF82, ai_roll_action, game::player::roll_action)
VS2_GAME_FUNCTION(0x0C062790, ai_candidate_qualifies, game::player::candidate_qualifies)
