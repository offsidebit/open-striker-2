// AI scans over the players of the context's table (+0xC4, 0x2C entries, 4 bytes each) and the candidate checks built
// on them. They read the caller's "current object" (r14) as a ContextPointer whose fields are named by offset only
// because what that record is has not been established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTable = 196;            // in the context: one pointer per player
constexpr uint32_t kTypeTraitTable = 0x0C12BF13;  // one byte per 4 bytes; bit 0x10 is tested here
constexpr uint32_t kRolePickFunction = 0x0C06511A;
constexpr uint32_t kAngleCheckFunction =
    0x0C0F85BC;  // player_heading_within_goal_posts(record, angle, out, 5): non-zero on success
constexpr uint32_t kChaseTargetFunction = 0x0C06F7B6;

uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayerTable + 4 * index);
}

}  // namespace

// Whether any player listed for the other player's group (the context's +0x4C table by its byte +0x0F, entries from
// +4) matches `object` closely: for the 11 entries (44 bytes), each player's team record holds a position pair
// (+0x20C, +0x210); the
// object's floats (+0x470, +0x478) must be within `positionLimit` of it and within `playerLimit` of the player's own
// (+0x470, +0x478), and the team record's float +0x220 must not exceed 8. Returns 1 for the first such player.
int32_t scan_players_in_zone(uint32_t object, float positionLimit, float playerLimit, ContextPointer context) {
    constexpr float kMaxValue = 8.0f;
    const int32_t group = load<int8_t>(object + 15);
    const uint32_t list = load<uint32_t>(context.address + 76 + 4 * static_cast<uint32_t>(group));
    for (uint32_t offset = 0; offset < 44; offset += 4) {
        const uint32_t player = player_at(context, load<uint32_t>(list + 4 + offset));
        const uint32_t team = Player(player).team();
        const float zoneX = load<float>(team + 524);
        const float zoneZ = load<float>(team + 528);
        if (std::fabs(load<float>(object + 1136) - zoneX) > positionLimit) continue;
        if (std::fabs(load<float>(object + 1144) - zoneZ) > positionLimit) continue;
        if (std::fabs(load<float>(object + 1136) - load<float>(player + 1136)) > playerLimit) continue;
        if (std::fabs(load<float>(object + 1144) - load<float>(player + 1144)) > playerLimit) continue;
        if (load<float>(team + 544) > kMaxValue) continue;
        return 1;
    }
    return 0;
}

// Picks the player index (stored to *outIndex): the byte +0x7E of the context's +0x14 record, or the word +0x1C of its
// +0x10 record when that byte is -2. Returns 1 when that player's float +0x4A0 does not exceed its entry's float +0x74
// by more than 4 plus a margin (5 or 3 depending on bit 0x10 of the entry type's trait byte), else 0.
int32_t limit_check_current(uint32_t outIndex, ContextPointer context) {
    constexpr float kBase = 4.0f;
    constexpr float kWide = 5.0f;
    constexpr float kNarrow = 3.0f;
    const uint32_t record = load<uint32_t>(context.address + 20);
    int32_t index = load<int8_t>(record + 126);
    if (index == -2) index = static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + 16) + 28));
    store<uint32_t>(outIndex, static_cast<uint32_t>(index));
    const uint32_t player = player_at(context, static_cast<uint32_t>(index));
    const uint32_t team = Player(player).team();
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) +
                                          4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 68))));
    const float now = load<float>(player + 1184);
    float limit = load<float>(entry + 116) + kBase;
    const uint32_t trait = static_cast<uint32_t>(load<int8_t>(kTypeTraitTable + 4 * load<uint8_t>(entry + 17)));
    const float margin = (trait & 0x10) != 0 ? kWide : kNarrow;
    if (load<float>(team + 148) > kNarrow) return 0;
    limit = limit + margin;
    return now > limit ? 0 : 1;
}

// Like limit_check_current but for the player named by the +0x10 record's word +0x1C: 0 when that is -2 or the float
// at +0xC of the +4 record's +0x3898 record is not above 0.8; otherwise stores the index to *outIndex and returns 1
// when the player's team byte +0x77 is set, its float +0x94 is at most 3, and its float +0x4A0 does not exceed the
// entry's float +0x74 plus 4 plus 3.
int32_t limit_check_candidate(uint32_t outIndex, ContextPointer context) {
    constexpr float kLow = 0x1.999998p-1f;  // game value 0.79999995
    constexpr float kBase = 4.0f;
    constexpr float kMargin = 3.0f;
    const uint32_t record = load<uint32_t>(context.address + 16);
    if (load<int32_t>(record + 28) == -2) return 0;
    const uint32_t world = load<uint32_t>(context.address + 4);
    if (!(kLow > load<float>(load<uint32_t>(world + 14488) + 12))) return 0;
    const uint32_t index = load<uint32_t>(load<uint32_t>(context.address + 16) + 28);
    store<uint32_t>(outIndex, index);
    const uint32_t player = player_at(context, index);
    const uint32_t team = Player(player).team();
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) +
                                          4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 68))));
    const float now = load<float>(player + 1184);
    float limit = load<float>(entry + 116) + kBase;
    if (load<int8_t>(team + 119) == 0) return 0;
    if (load<float>(team + 148) > kMargin) return 0;
    limit = limit + kMargin;
    return now > limit ? 0 : 1;
}

// Marks the target of `player`'s action: with the byte +0x8A of `player` at 2 or 13 it only runs the chase-target
// helper for `other`; otherwise, when limit_check_candidate accepts, sets byte +0x341 to 3 in the chosen player's team
// record.
void mark_target(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(12);  // saved pr and two locals; the index found below is at the first
    switch (load<uint8_t>(player + 138)) {
        case 2:
        case 13: call_game<void>(kChaseTargetFunction, other); return;
        default: break;
    }
    if (limit_check_candidate(frame[0], context) == 0) return;
    const uint32_t chosen = player_at(context, load<uint32_t>(frame[0]));
    store<uint8_t>(Player(chosen).team() + 833, 3);
}

// Gate for starting something between `player`, `other` and a `candidate` (all read-only apart from one flag):
// returns 0 when the byte +0x84 of `player` is already set (it is set by this call otherwise), or when the candidate's
// id (byte +0x0C) equals the +0x10 record's word +0x1C or the +0x14 record's byte +0x7E. Otherwise, when byte +0xCB of
// `player` is clear, the byte +0x77 of `other`'s team record is 1 and its id (+0x44) is not 512 or 513, the answer is
// that of the role pick helper; else 1 exactly when byte +0xCB is clear.
int32_t start_gate(uint32_t player, uint32_t other, uint32_t candidate, ContextPointer context) {
    GuestFrame frame(12);  // saved r13 and pr, one local
    const uint32_t team = Player(other).team();
    const int32_t id = load<int16_t>(other + 68);
    const int32_t candidateId = load<int8_t>(candidate + 12);
    if (load<int8_t>(player + 132) != 0) return 0;
    store<uint8_t>(player + 132, 1);
    if (load<int32_t>(load<uint32_t>(context.address + 16) + 28) == candidateId) return 0;
    if (load<int8_t>(load<uint32_t>(context.address + 20) + 126) == candidateId) return 0;
    if (load<int8_t>(player + 203) == 0 && load<int8_t>(team + 119) == 1 && id != 512 && id != 513) {
        return call_game<uint32_t>(kRolePickFunction, other, candidate);
    }
    return load<int8_t>(player + 203) == 0 ? 1 : 0;
}

// Returns 1 unless the player's byte +0xC7 is one of 64, 66..69, 73 and a further test fails. That test is, when
// the +0x10 record's word +0x5C is 1, whether the absolute value of its float +0x24 is within 3.785; otherwise the
// angle helper is asked about a 16-bit angle (the other's word +0x88, negated when `flag` is set, plus the signed
// 16-bit word at +0x2A8 of the team record).
int32_t angle_gate(uint32_t player, uint32_t other, uint32_t record, uint32_t flag, ContextPointer context) {
    constexpr float kLimit = 0x1.e47aep+1f;  // game value 3.78499985
    uint32_t value = load<uint32_t>(record + 136);
    if ((flag & 0xFF) != 0) value = 0u - value;
    const uint32_t angle = (value + static_cast<uint32_t>(load<int16_t>(Player(other).team() + 680))) & 0xFFFF;
    switch (Player(player).byte_0xc7()) {
        case 68:
        case 69:
        case 66:
        case 67:
        case 64:
        case 73: break;
        default: return 1;
    }
    const uint32_t control = load<uint32_t>(context.address + 16);
    if (load<uint32_t>(control + 92) == 1) {
        return std::fabs(load<float>(control + 36)) > kLimit ? 0 : 1;
    }
    GuestFrame frame(16);
    return call_game<uint32_t>(kAngleCheckFunction, other, angle, frame[4], 5u) != 0 ? 1 : 0;
}

// Both pair-field checks must pass: with the context's +0x28 table, key = `other`'s byte +0x0C and mask 0x1FE00, and
// key = `player`'s byte +0x0C and a second mask (0x1E000 when the word at +0x3C0 of `player`'s team record is 16,
// else 0x1E00). Returns 1 when both are non-zero, else 0.
int32_t pair_fields_present(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(20);  // saved r13 and pr, three locals
    constexpr uint32_t kFirstMask = 0x0001FE00;
    const uint32_t secondMask = load<uint32_t>(Player(player).team() + 960) == 16 ? 0x0001E000u : 7680u;
    const uint32_t table = load<uint32_t>(context.address + 40);
    const uint32_t otherKey = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12)));
    if (call_game<uint32_t>(refs::kPairGetField, table, otherKey, kFirstMask) == 0) return 0;
    const uint32_t playerKey = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 12)));
    if (call_game<uint32_t>(refs::kPairGetField, load<uint32_t>(context.address + 40), playerKey, secondMask) == 0) {
        return 0;
    }
    return 1;
}

// Looks through the first two group entries of the context's table (+0x4C): returns 1 when one of them has a player
// index (+0x3B8) that is not -2 whose team record's +0x274 sub-record has a trait bit 0x10 for its type byte (+0x8A),
// whose entry float +0x74 plus 4 is not below the player's float +0x4A0, and whose byte +0x71 is 1. Returns 0 up front
// when the other's id (+0x0C) equals the first group's word +0x3B8 or the +8 record's word +0xCC.
int32_t group_has_ready_player(uint32_t /*unused*/, uint32_t other, ContextPointer context) {
    constexpr float kMargin = 4.0f;
    constexpr uint32_t kTraitTable = 0x0C12BF10;
    const uint32_t key = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12)));
    const int32_t group = load<int8_t>(other + 14);
    const uint32_t first = load<uint32_t>(context.address + 76 + 4 * static_cast<uint32_t>(group));
    if (load<uint32_t>(first + 952) == key) return 0;
    if (load<uint32_t>(load<uint32_t>(context.address + 8) + 204) == key) return 0;
    for (uint32_t offset = 0; offset < 8; offset += 4) {
        const uint32_t entry = load<uint32_t>(context.address + 76 + offset);
        const uint32_t index = load<uint32_t>(entry + 952);
        if (index == 0xFFFFFFFEu) continue;
        const uint32_t player = player_at(context, index);
        const uint32_t sub = Player(player).team() + 628;
        const uint32_t type = load<uint8_t>(sub + 138);
        if ((static_cast<uint32_t>(load<int8_t>(kTraitTable + 4 * type + 3)) & 0x10) == 0) continue;
        if (load<float>(player + 1184) > load<float>(load<uint32_t>(sub) + 116) + kMargin) continue;
        if (load<int8_t>(sub + 113) != 1) continue;
        return 1;
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05C622, ai_scan_players_in_zone, game::player::scan_players_in_zone)
VS2_GAME_FUNCTION(0x0C06F850, ai_get_current_target, game::player::limit_check_current)
VS2_GAME_FUNCTION(0x0C06F8EC, ai_limit_check_candidate, game::player::limit_check_candidate)
VS2_GAME_FUNCTION(0x0C06F740, ai_mark_target, game::player::mark_target)
VS2_GAME_FUNCTION(0x0C0650A4, ai_start_gate, game::player::start_gate)
VS2_GAME_FUNCTION(0x0C05D10C, ai_angle_gate, game::player::angle_gate)
VS2_GAME_FUNCTION(0x0C0654B0, ai_pair_fields_present, game::player::pair_fields_present)
VS2_GAME_FUNCTION(0x0C067F06, ai_group_has_ready_player, game::player::group_has_ready_player)
