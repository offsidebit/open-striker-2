// The search for a team's target slot: which of the two players of the team's pair (by the side of the world point,
// the team's lane mode and the map cell its active player faces) becomes the target, provided the team's levels,
// the target's kind and the match clock allow it.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kProbeCell = 0x0C100360;        // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;  // player_check_match_owner() -> non-zero in owner states
constexpr uint32_t kCellFlagsAt = 0x0C0E17F2;      // map_cell_flags_at(team index, angle) -> s8 cell kind
constexpr uint32_t kFreeLane = 0x0C0E33BE;         // ai_point_is_free_lane(player, 1) -> 1 when free

// Team record.
constexpr uint32_t kTeamSide = 0, kTeamOtherSide = 1;  // s8: indices of the slot flag words
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8, chosen by the sign of the world z
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8 modes
constexpr uint32_t kGoalLine = 76;          // float
constexpr uint32_t kUseFixedPair = 124;     // s8: 0 takes the pair from the role codes
constexpr uint32_t kLineMode = 128;         // s8
constexpr uint32_t kFixedPair = 157;        // s8 pair: +0 and +4
constexpr uint32_t kRiskMode = 180;         // s8: 0, 1 or other scale the clock limit
constexpr uint32_t kRoleCodes = 382;        // s8 role codes +0 and +4 (slot code = slot + 47)
constexpr uint32_t kCodeSlots = 387 - 47;   // + slot code: player number
constexpr uint32_t kTargetSide = 640;       // word: the side chosen (0 or 1)
constexpr uint32_t kSlotFlags = 720;        // 4 bytes per side; byte +3 is a count
constexpr uint32_t kLevel = 731;            // s8
constexpr uint32_t kLaneMode = 733;         // s8: 0, 1 or other
constexpr uint32_t kTeamFlags736 = 736;     // word
constexpr uint32_t kActiveSlot = 776;       // word: player number

// Player and AI records.
constexpr uint32_t kPlayerTeam = 14;        // s8
constexpr uint32_t kPlayerX = 1136;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiLinked = 15;          // s8: 1 excludes the player
constexpr uint32_t kAiFacing = 124;         // word
constexpr uint32_t kAiKind = 176;           // s8
constexpr uint32_t kAiKindB = 177, kAiKindC = 178;  // s8: 3 excludes the player

// Match state and world.
constexpr uint32_t kStateSide = 52, kStateClock = 56, kStateOwner = 80;  // words
constexpr uint32_t kWorldX = 14692, kWorldZ = 14696;  // floats

constexpr int32_t kNone = -2;
constexpr uint32_t kProbeSlot = 2;
constexpr int32_t kProbeHit = 4;
constexpr float kLineScale = 6.0f;

uint32_t slot_count(uint32_t team, uint32_t sideField) {
    return static_cast<uint32_t>(static_cast<int32_t>(
        load<int8_t>(team + kSlotFlags + 4 * static_cast<uint32_t>(load<int8_t>(team + sideField)) + 3)));
}

}  // namespace

// Returns the player number of the team's target (and stores the side chosen at +640), or -2. Nothing is chosen
// unless the match state's side word is the team's, the match is in an owner state and the level (+731) is not 3
// (nor 2 with risk mode 2, nor 0 with bit 1 of +736). The side - 0 or 1, from the side flag of the world point's z -
// is kept or swapped by the lane mode (+733): mode 0 keeps it when the active player's lane is not free, mode 1 by
// the map cell kind the active player faces (and, for other kinds, the probe at the world point), other modes swap
// for kinds 3/5 (side 1) and 4/7 (side 0) and give up otherwise. The pair comes from the role codes or the fixed
// pair (+157/+161); in mode 3 past six goal-line units ahead of the second, only the match state's owner qualifies.
// The target must be free (AI +15 not 1, kinds +178/+177 not 3), the match clock (+56) must have reached
// level * n * level * n (n = 1 + |level - kind|) times 6, 12 or 24 by the risk mode, and the slot counts of both
// sides (+720) must allow one more.
int32_t player_search_target_slot(uint32_t team, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // r11-r13, pr, MACL and 8 bytes of locals
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    const uint32_t world = ctx.world();
    const int32_t probe =
        call_game<int32_t>(kProbeCell, team, kProbeSlot, load<float>(world + kWorldX), load<float>(world + kWorldZ));
    if (load<int32_t>(ctx.state() + kStateSide) != load<int8_t>(team + kTeamSide)) return kNone;
    if (call_game<int32_t>(kCheckMatchOwner) == 0) return kNone;
    if (load<int8_t>(team + kLevel) == 3) return kNone;
    if (load<int8_t>(team + kLevel) == 2 && load<int8_t>(team + kRiskMode) == 2) return kNone;
    if (load<int8_t>(team + kLevel) == 0 && (load<uint32_t>(team + kTeamFlags736) & 2) != 0) return kNone;

    const uint32_t active = ctx.player(load<int32_t>(team + kActiveSlot));
    const uint32_t activeAi = load<uint32_t>(active + kPlayerAi);
    const int8_t cell = static_cast<int8_t>(call_game<int32_t>(
        kCellFlagsAt, static_cast<int32_t>(load<int8_t>(active + kPlayerTeam)), load<uint32_t>(activeAi + kAiFacing)));
    const bool positive = load<float>(ctx.world() + kWorldZ) > 0.0f;
    const uint32_t side = load<int8_t>(team + (positive ? kSideFlagPositive : kSideFlagNegative)) == 0 ? 0 : 1;
    const uint32_t otherSide = 1 - side;

    uint32_t chosen;
    switch (load<int8_t>(team + kLaneMode)) {
        case 0:
            if (call_game<int32_t>(kFreeLane, active, 1) == 1) return kNone;
            chosen = side;
            break;
        case 1:
            if (cell == 1 || cell == 6)
                chosen = side;
            else if (cell == 5)
                chosen = side != 0 ? otherSide : side;
            else if (cell == 7)
                chosen = side != 1 ? otherSide : side;
            else
                chosen = probe == kProbeHit ? otherSide : side;
            break;
        default:
            if (cell == 5 || cell == 3) {
                if (side == 0) return kNone;
            } else if (cell == 7 || cell == 4) {
                if (side == 1) return kNone;
            } else {
                return kNone;
            }
            chosen = otherSide;
            break;
    }

    int32_t first, second;
    if (load<int8_t>(team + kUseFixedPair) == 0) {
        first = load<int8_t>(team + kCodeSlots + load<int8_t>(team + kRoleCodes));
        second = load<int8_t>(team + kCodeSlots + load<int8_t>(team + kRoleCodes + 4));
    } else {
        second = load<int8_t>(team + kFixedPair + 4);
        first = load<int8_t>(team + kFixedPair);
    }
    int32_t target = chosen == 0 ? first : second;
    const int32_t other = chosen == 0 ? second : first;
    const float line = kLineScale * load<float>(team + kGoalLine) + load<float>(ctx.player(other) + kPlayerX);
    const bool ahead = load<float>(ctx.player(target) + kPlayerX) > line;
    if (load<int8_t>(team + (ahead ? kModeAhead : kModeBehind)) == 3) {
        if (load<int32_t>(ctx.state() + kStateOwner) != other) return kNone;
        target = other;
    }

    const uint32_t targetAi = load<uint32_t>(ctx.player(target) + kPlayerAi);
    if (load<int8_t>(targetAi + kAiLinked) == 1) return kNone;
    if (load<int8_t>(targetAi + kAiKindC) == 3) return kNone;
    if (side == chosen && load<int8_t>(targetAi + kAiKindB) == 3) return kNone;

    const int32_t kind = load<int8_t>(targetAi + kAiKind);
    const int32_t level = load<int8_t>(team + kLevel);
    const uint32_t spread = static_cast<uint32_t>(level - kind >= 0 ? level - kind : kind - level) + 1;
    const uint32_t weight = static_cast<uint32_t>(level) * (spread * (static_cast<uint32_t>(level) * spread));
    const int8_t risk = load<int8_t>(team + kRiskMode);
    const int32_t limit = static_cast<int32_t>(risk == 0 ? weight * 6 : risk == 1 ? weight * 12 : weight * 24);
    if (!(load<int32_t>(ctx.state() + kStateClock) >= limit)) return kNone;

    // The pair's own side may take one more when it is not in line mode 3 (unless the kind is 3 in risk mode 0).
    const bool extra = load<int8_t>(team + kLineMode) != 3 && (kind != 3 || load<int8_t>(team + kRiskMode) == 0);
    const int32_t ownCount = static_cast<int32_t>(slot_count(team, kTeamSide)) + (extra ? 1 : 0);
    if (!(ownCount >= static_cast<int32_t>(slot_count(team, kTeamOtherSide)))) return kNone;
    if (slot_count(team, kTeamOtherSide) != 0) {
        int32_t lineCount = load<int8_t>(team + kLineMode);
        if (load<int8_t>(team + kLineMode) != 3 && (kind != 3 || load<int8_t>(team + kRiskMode) == 0)) --lineCount;
        if (!(static_cast<int32_t>(slot_count(team, kTeamSide)) >= lineCount)) return kNone;
    }
    store<uint32_t>(team + kTargetSide, chosen);
    return target;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1010F0, player_search_target_slot, game::player::player_search_target_slot)
