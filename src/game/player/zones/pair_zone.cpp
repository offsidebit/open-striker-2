// A 0/1 test for a pair of players against an entry of a candidate record, built from the players' axis values,
// the team's combined zone code at the entry's point and the team's role tables. The meaning of the result is not
// established; 0 is returned whenever one of the "excluded"
// combinations below holds.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAxisValue = 0x0C0C9A04;     // player_get_axis_value(owner) -> byte
constexpr uint32_t kCombinedZone = 0x0C1004C0;  // player_combined_zone(team, x, z) -> 0..3
constexpr uint32_t kKindFlagTest = 0x0C10A056;  // player_kind_flag_test(code, flag) -> non-zero when set

// Candidate record: three float/word arrays indexed by the entry.
constexpr uint32_t kEntryX = 56, kEntryZ = 64;  // floats
constexpr uint32_t kEntryAngle = 72;            // word: an angle compared with the team's +88

// Player fields.
constexpr uint32_t kPlayerSide = 14;   // s8: index into MatchContext::team
constexpr uint32_t kPlayerSlot = 12;   // s8
constexpr uint32_t kPlayerOwner = 0xD00;

// Team record fields.
constexpr uint32_t kTeamAngle = 88;          // s16
constexpr uint32_t kFixedRoles = 124;        // s8: 0 = roles come from the formation tables
constexpr uint32_t kPhase = 125;             // s8
constexpr uint32_t kFixedPair = 154;         // s8 slots (fixed roles), entries 0 and 2
constexpr uint32_t kFixedQuad = 157;         // s8 slots (fixed roles), entries 0 and 4
constexpr uint32_t kPairCodes = 379;         // s8 codes, entries 0 and 2
constexpr uint32_t kQuadCodes = 382;         // s8 codes, entries 0 and 4
constexpr uint32_t kSlotOfCode = 387;        // s8 per code - 47
constexpr uint32_t kMarkSlot = 628;          // s8; 4 = none
constexpr uint32_t kTarget = 632;            // word; -2 = none
constexpr uint32_t kTargetSlot = 640;        // word
constexpr uint32_t kTeamFlags = 740;         // word; bit 0x10 tested

constexpr int32_t kMaxAngle = 14563;

// The slot byte of a role entry: from the formation code tables or from the fixed slot list.
int32_t role_slot(uint32_t team, uint32_t codes, uint32_t fixed, uint32_t entry) {
    if (load<int8_t>(team + kFixedRoles) == 0) {
        const int32_t code = load<int8_t>(team + codes + entry);
        return load<int8_t>(team + kSlotOfCode + static_cast<uint32_t>(code - 47));
    }
    return load<int8_t>(team + fixed + entry);
}

}  // namespace

// Returns 0 when the pair is excluded: by the axis values (1 and 3, or 3 and 1) with zone flag 12, by phase 2 with
// both values 3 and team flag 0x10, or when the second player holds the team's marked-slot role or (with a target)
// its target role. Returns 1 when the zone lacks flag 3, when the entry's angle is 14563 or more away from the
// team's, when no role is excluded, or when the team has no target.
int32_t pair_zone_check(uint32_t candidates, uint32_t first, uint32_t second, int32_t entry, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // r8..r13, pr and three local words
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    const uint32_t team = ctx.team(load<int8_t>(first + kPlayerSide));
    const uint32_t secondOwner = load<uint32_t>(second + kPlayerOwner);
    const uint32_t firstOwner = load<uint32_t>(first + kPlayerOwner);
    const uint8_t firstAxis = static_cast<uint8_t>(call_game<uint32_t>(kAxisValue, firstOwner));
    const uint8_t secondAxis = static_cast<uint8_t>(call_game<uint32_t>(kAxisValue, secondOwner));
    const uint32_t offset = 4 * static_cast<uint32_t>(entry);
    const float x = load<float>(candidates + kEntryX + offset);
    const float z = load<float>(candidates + kEntryZ + offset);
    // The zone code travels through a stack byte, so the tests see it sign-extended.
    const int32_t zone = static_cast<int8_t>(call_game<uint32_t>(kCombinedZone, team, x, z));
    const auto zone_flag = [zone](int32_t flag) { return call_game<int32_t>(kKindFlagTest, zone, flag) != 0; };

    if (firstAxis == 1 && secondAxis == 3 && zone_flag(12)) return 0;
    if (load<int8_t>(team + kPhase) == 2 && firstAxis == 3 && secondAxis == 3 &&
        (load<uint32_t>(team + kTeamFlags) & 0x10) != 0) {
        return 0;
    }
    if (!zone_flag(3)) return 1;
    const uint32_t teamAngle = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(team + kTeamAngle)));
    const int32_t difference = static_cast<int16_t>(teamAngle - load<uint32_t>(candidates + kEntryAngle + offset));
    if (((difference >= 0 ? difference : -difference) & 0xFFFF) >= kMaxAngle) return 1;
    if (firstAxis == 3 && secondAxis == 1 && zone_flag(12)) return 0;

    const int32_t secondSlot = load<int8_t>(second + kPlayerSlot);
    if (load<int8_t>(team + kMarkSlot) != 4) {
        const uint32_t pairEntry = load<uint32_t>(team + kTargetSlot) == 0 ? 2 : 0;
        if (role_slot(team, kPairCodes, kFixedPair, pairEntry) == load<int8_t>(second + kPlayerSlot)) return 0;
    }
    if (static_cast<int32_t>(load<uint32_t>(team + kTarget)) == -2) return 1;
    const uint32_t quadEntry = load<uint32_t>(team + kTargetSlot) == 0 ? 4 : 0;
    return role_slot(team, kQuadCodes, kFixedQuad, quadEntry) == secondSlot ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1071F4, ai_pair_zone_check, game::player::pair_zone_check)
