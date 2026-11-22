// The team's per-frame code words: three codes (+560..+568, previous ones at +572..+580) and five role codes
// (+584..+600, previous ones at +604..+620), rebuilt every frame. The
// codes are small numbers (9, 10, 11, 17, 18, 39, 40, 43, 44, or slot bytes) whose meaning is not established; the
// names below only describe the structure of the decisions.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSwitchCandidate = 0x0C0FF904;  // player_is_switch_candidate(team) -> 1 / 0
constexpr uint32_t kProbeCell = 0x0C100360;        // player_probe_cell(team, 2, x, z) -> 0..4
constexpr uint32_t kOwnerCheck = 0x0C0E33BE;       // ai_point_is_free_lane(player, 1) -> 1 / other
constexpr uint32_t kKindFlagTest = 0x0C10A056;     // player_kind_flag_test(kind, flag) -> non-zero when set

constexpr int32_t kNoCode = -2;

// Team record fields.
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8, picked by the sign of the world's +14696
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8 modes
constexpr uint32_t kGoalLine = 76;           // float
constexpr uint32_t kFixedRoles = 124;        // s8: 0 = roles come from the formation tables
constexpr uint32_t kPhase = 125;             // s8: 1, 2, 3 select the rule set
constexpr uint32_t kRoleSlots = 146;         // s8 per role (when +124 is set)
constexpr uint32_t kCellOfCode = 336;        // s8 per code - 47
constexpr uint32_t kMemberOfCell = 347;      // s8 per cell
constexpr uint32_t kCodeOfRole = 371;        // s8 per role
constexpr uint32_t kMembers = 4;             // words: player indices
constexpr uint32_t kCodes = 560, kCodesPrevious = 572;  // three words each
constexpr uint32_t kCodeA = 560, kCodeB = 564, kCodeC = 568;
constexpr uint32_t kMarkSlot = 628;          // s8
constexpr uint32_t kTarget = 632;            // word: player index, -2 = none
constexpr uint32_t kTargetSlot = 640;        // word
constexpr uint32_t kKind = 733, kKindAlt = 732;  // s8
constexpr uint32_t kRoleFlag = 126;          // s8: 1 = use role 2
constexpr uint32_t kRoleBytesB = 130;        // s8 per code slot: value stored by the second rule of 0C100B2C
constexpr uint32_t kRoleCellsB = 133, kRoleSlotsB = 149;  // s8 per role (when +124 is set)
constexpr uint32_t kCodeOfRoleB = 374;       // s8 per role
constexpr uint32_t kHolder = 624;            // word: player index
constexpr uint32_t kRoleCodes = 584, kRoleCodesPrevious = 604;  // five words each

constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kWorldMode = 0;           // s8 of the world record; 2 = no codes this frame
constexpr uint32_t kWorldOffset = 14696;     // float of the world record

uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + 0xC4 + 4 * index);  // MatchContext::player
}

// The player index for a role from the formation tables: code (per role) -> cell -> member -> member word.
uint32_t formation_member(uint32_t team, uint32_t codeTable, uint32_t role) {
    const int32_t code = load<int8_t>(team + codeTable + role);
    const int32_t cell = load<int8_t>(team + kCellOfCode + static_cast<uint32_t>(code - 47));
    const int32_t member = load<int8_t>(team + kMemberOfCell + static_cast<uint32_t>(cell));
    return load<uint32_t>(team + kMembers + 4 * static_cast<uint32_t>(member));
}

}  // namespace

// Saves and clears the three codes, then - unless the world mode is 2 or the team is a switch candidate - derives
// two facts: `kindSet` (kind +733 has flag 9, or +733 and +732 are both 2) and, when the team has a target (+632),
// whether the target is ahead of the role player chosen by the phase (`ahead`, mode 2) and whether the target slot
// is the marked one (`marked`). The phase +125 then picks the codes; where the sign of the world's +14696 matters
// the side flag +58 (positive) or +59 selects between two codes, and its magnitude is compared with 14.6.
void team_update_codes(uint32_t team, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // r10..r13, pr and one local word
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    for (uint32_t offset = 0; offset < 12; offset += 4) {
        store<uint32_t>(team + kCodesPrevious + offset, load<uint32_t>(team + kCodes + offset));
        store<int32_t>(team + kCodes + offset, kNoCode);
    }
    if (load<int8_t>(ctx.world() + kWorldMode) == 2) return;
    if (call_game<int32_t>(kSwitchCandidate, team) == 1) return;

    const int32_t kind = load<int8_t>(team + kKind);
    bool kindSet = call_game<int32_t>(kKindFlagTest, kind, 9) != 0;
    if (!kindSet) kindSet = kind == 2 && load<int8_t>(team + kKindAlt) == 2;

    bool ahead = false, marked = false;
    if (static_cast<int32_t>(load<uint32_t>(team + kTarget)) != kNoCode) {
        uint32_t role;
        if (load<int8_t>(team + kPhase) == 1) {
            role = 1;
        } else {
            role = load<uint32_t>(team + kTargetSlot) == 0 ? 0 : 2;
        }
        uint32_t roleIndex;
        if (load<int8_t>(team + kFixedRoles) == 0) {
            roleIndex = formation_member(team, kCodeOfRole, role);
        } else {
            roleIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kRoleSlots + role)));
        }
        const uint32_t rolePlayer = player_at(context, roleIndex);
        const uint32_t target = player_at(context, load<uint32_t>(team + kTarget));
        const float limit = 10.0f * load<float>(team + kGoalLine) + load<float>(rolePlayer + kPlayerX);
        const int8_t mode = load<int8_t>(team + (load<float>(target + kPlayerX) > limit ? kModeAhead : kModeBehind));
        if (mode == 2) {
            ahead = true;
            marked = static_cast<int32_t>(load<uint32_t>(team + kTargetSlot)) == load<int8_t>(team + kMarkSlot);
        }
    }

    const float kNear = float_from_bits(0x41699998);  // 14.599998
    const float offset = load<float>(ctx.world() + kWorldOffset);
    const bool sideFlag = load<int8_t>(team + (offset > 0.0f ? kSideFlagPositive : kSideFlagNegative)) != 0;
    const bool targetSlotZero = load<uint32_t>(team + kTargetSlot) == 0;

    switch (load<int8_t>(team + kPhase)) {
        case 1:
            if (ahead && !marked) {
                store<uint32_t>(team + kCodeB, targetSlotZero ? 9 : 10);
            } else if (kindSet) {
                if (kNear > std::fabs(offset)) {
                    store<uint32_t>(team + kCodeB, sideFlag ? 39 : 40);
                } else {
                    store<uint32_t>(team + kCodeB, sideFlag ? 10 : 9);
                }
            } else if (std::fabs(offset) > kNear) {
                store<uint32_t>(team + kCodeB, sideFlag ? 40 : 39);
            }
            break;
        case 2:
            if (ahead) {
                if (targetSlotZero) {
                    if (!marked) store<uint32_t>(team + kCodeA, 17);
                    store<uint32_t>(team + kCodeC, 40);
                } else {
                    if (!marked) store<uint32_t>(team + kCodeC, 18);
                    store<uint32_t>(team + kCodeA, 39);
                }
            } else if (kindSet) {
                store<uint32_t>(team + (sideFlag ? kCodeA : kCodeC), sideFlag ? 39 : 40);
            } else if (std::fabs(offset) > kNear) {
                store<uint32_t>(team + (sideFlag ? kCodeC : kCodeA), sideFlag ? 40 : 39);
            }
            break;
        case 3:
            if (!ahead) break;
            if (targetSlotZero) {
                if (!marked) {
                    store<uint32_t>(team + kCodeA, 17);
                } else {
                    store<uint32_t>(team + kCodeA, 11);
                    store<uint32_t>(team + kCodeB, 18);
                }
            } else if (!marked) {
                store<uint32_t>(team + kCodeC, 18);
            } else {
                store<uint32_t>(team + kCodeC, 11);
                store<uint32_t>(team + kCodeB, 17);
            }
            break;
        default: break;
    }
}

// Saves and clears the five role codes (+584 -> +604), then sets at most one of them. First rule (unless +628 is 4):
// for the role picked by +126/+628, when the team's holder (+624) is ahead of the role's player (mode 2), the role's
// cell (8, 17 or 18) and +628 give the code (18/17, 43 or 44). Otherwise, unless the phase +125 is 3, the first set
// code word (+560..+568) decides: the cell probe of its role player (player_probe_cell, 4 = give up) and the code
// (17/39 when the probe gives 0, 18/40 when it gives 1) store the slot byte +130 of that code into the role code
// picked by +126 and the probe result.
void team_update_role_codes(uint32_t team, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // r8..r13, pr and two local words
    const GuestFrame frame(kFrameBytes);

    for (uint32_t offset = 0; offset < 20; offset += 4) {
        store<uint32_t>(team + kRoleCodesPrevious + offset, load<uint32_t>(team + kRoleCodes + offset));
        store<int32_t>(team + kRoleCodes + offset, kNoCode);
    }

    bool set = false;
    if (load<int8_t>(team + kMarkSlot) != 4) {
        uint32_t role;
        if (load<int8_t>(team + kRoleFlag) == 1) {
            role = 2;
        } else {
            role = load<int8_t>(team + kMarkSlot) == 0 ? 1 : 3;
        }
        int32_t cell;
        uint32_t roleIndex;
        if (load<int8_t>(team + kFixedRoles) == 0) {
            const int32_t code = load<int8_t>(team + kCodeOfRoleB + role);
            cell = load<int8_t>(team + kCellOfCode + static_cast<uint32_t>(code - 47));
            const int32_t member = load<int8_t>(team + kMemberOfCell + static_cast<uint32_t>(cell));
            roleIndex = load<uint32_t>(team + kMembers + 4 * static_cast<uint32_t>(member));
        } else {
            roleIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kRoleSlotsB + role)));
            cell = load<int8_t>(team + kRoleCellsB + role);
        }
        const uint32_t rolePlayer = player_at(context, roleIndex);
        const uint32_t holder = player_at(context, load<uint32_t>(team + kHolder));
        const float limit = 8.0f * load<float>(team + kGoalLine) + load<float>(rolePlayer + kPlayerX);
        const int8_t mode = load<int8_t>(team + (load<float>(holder + kPlayerX) > limit ? kModeAhead : kModeBehind));
        if (mode == 2) {
            int32_t code = kNoCode;
            if (cell == 8) {
                code = load<int8_t>(team + kMarkSlot) == 0 ? 18 : 17;
            } else if (cell == 17) {
                if (load<int8_t>(team + kMarkSlot) == 0) code = 43;
            } else if (cell == 18) {
                if (load<int8_t>(team + kMarkSlot) == 1) code = 44;
            }
            if (code != kNoCode) {
                set = true;
                store<int32_t>(team + kRoleCodes + 4 * role, code);
            }
        }
    }
    if (set || load<int8_t>(team + kPhase) == 3) return;

    for (uint32_t slot = 0; slot < 3; ++slot) {
        const int32_t code = static_cast<int32_t>(load<uint32_t>(team + kCodes + 4 * slot));
        if (code == kNoCode) continue;
        uint32_t role = slot;
        if (load<int8_t>(team + kPhase) == 2) {
            if (load<uint32_t>(team + kCodeA) == 17) {
                role = 0;
            } else if (load<uint32_t>(team + kCodeC) == 18) {
                role = 2;
            }
        }
        uint32_t roleIndex;
        if (load<int8_t>(team + kFixedRoles) == 0) {
            roleIndex = formation_member(team, kCodeOfRole, role);
        } else {
            roleIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kRoleSlots + role)));
        }
        const uint32_t rolePlayer = player_at(context, roleIndex);
        const int32_t probe = call_game<int32_t>(kProbeCell, team, 2, load<float>(rolePlayer + kPlayerX),
                                                 load<float>(rolePlayer + kPlayerZ));
        if (probe == 4) return;
        uint32_t target;
        if (load<int8_t>(team + kRoleFlag) == 1) {
            target = 2;
        } else {
            target = probe == 0 ? 1 : 3;
        }
        const int32_t current = static_cast<int32_t>(load<uint32_t>(team + kCodes + 4 * slot));
        if (current == 17 || current == 39) {
            if (probe == 0) store<int32_t>(team + kRoleCodes + 4 * target, load<int8_t>(team + kRoleBytesB + slot));
        } else if (current == 18 || current == 40) {
            if (probe == 1) store<int32_t>(team + kRoleCodes + 4 * target, load<int8_t>(team + kRoleBytesB + slot));
        }
        return;
    }
}

// Picks which of the team's two pair players becomes the marked one (+628 = 0 or 1, +624 = its slot byte +12), or
// gives up (+628 = 4). Runs only when +628 was already 4, the world mode is not 2, the opposing team's +808 is not 1,
// +127 is not 1, the team is no switch candidate and the match state's +52 names this side. The pair comes from the
// formation tables (+379/+381 -> +387) or from +154/+156; the kind +733 decides the order (0: by the owners' skill
// +252, after an owner check of the active player; 1: by the side flag for the world's +14696 against +692; 2: by the
// owners' +248). The chosen player must not be blocked (+15), in state 3 (+177) or behind in mode 3, and the match
// state's +56 must reach a cost built from +731 and the chosen owner's +176, scaled by the rotation +180.
void team_choose_marked_pair(uint32_t team, ContextPointer context) {
    constexpr uint32_t kSide = 0, kOtherSide = 1;
    constexpr uint32_t kBusy = 127;              // s8: 1 = no choice
    constexpr uint32_t kPairCodes = 379;         // two s8 codes, two bytes apart (+379, +381)
    constexpr uint32_t kPairOfCode = 387;        // s8 per code - 47
    constexpr uint32_t kPairFixed = 154;         // two s8 indices, two bytes apart (+154, +156)
    constexpr uint32_t kRotation = 180;          // s8
    constexpr uint32_t kSideReference = 692;     // float
    constexpr uint32_t kLevel = 731;             // s8
    constexpr uint32_t kActiveSlot = 776;        // word
    constexpr uint32_t kOtherTeamFlag = 808;     // word of the opposing team
    constexpr uint32_t kPlayerOwner = 0xD00;
    constexpr uint32_t kOwnerBlocked = 15, kOwnerLevel = 176, kOwnerState = 177;  // s8
    constexpr uint32_t kOwnerSkill = 252, kOwnerSpeed = 248;                    // floats
    constexpr uint32_t kStateSide = 52, kStateBudget = 56;                      // words of the match state
    constexpr int8_t kGiveUp = 4;

    const SavedMacl savedMacl;  // the original saves MACL around its call and its mul.l chain
    constexpr uint32_t kFrameBytes = 20;  // r11..r13, pr and macl
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const auto give_up = [team] { store<int8_t>(team + kMarkSlot, kGiveUp); };

    store<int8_t>(team + kMarkSlot + 1, load<int8_t>(team + kMarkSlot));
    if (load<int8_t>(ctx.world()) == 2) return give_up();
    if (load<uint32_t>(ctx.team(load<int8_t>(team + kOtherSide)) + kOtherTeamFlag) == 1) return give_up();
    if (load<int8_t>(team + kBusy) == 1) return give_up();
    if (call_game<int32_t>(kSwitchCandidate, team) == 1) return give_up();
    if (load<int8_t>(team + kMarkSlot) != kGiveUp) return;
    if (static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateSide)) != load<int8_t>(team + kSide)) return;

    int32_t first, second;
    if (load<int8_t>(team + kFixedRoles) == 0) {
        const int32_t codeA = load<int8_t>(team + kPairCodes);
        first = load<int8_t>(team + kPairOfCode + static_cast<uint32_t>(codeA - 47));
        const int32_t codeB = load<int8_t>(team + kPairCodes + 2);
        second = load<int8_t>(team + kPairOfCode + static_cast<uint32_t>(codeB - 47));
    } else {
        second = load<int8_t>(team + kPairFixed + 2);
        first = load<int8_t>(team + kPairFixed);
    }
    const auto owner_at = [context](int32_t index) {
        return load<uint32_t>(player_at(context, static_cast<uint32_t>(index)) + kPlayerOwner);
    };

    int8_t choice;  // 0: the first player, 1: the second
    switch (load<int8_t>(team + kKind)) {
        case 0: {
            const uint32_t active = player_at(context, load<uint32_t>(team + kActiveSlot));
            if (call_game<int32_t>(kOwnerCheck, active, 1) == 1) return give_up();
            const float firstSkill = load<float>(owner_at(first) + kOwnerSkill);
            const float secondSkill = load<float>(owner_at(second) + kOwnerSkill);
            choice = secondSkill > firstSkill ? 0 : 1;
            break;
        }
        case 1: {
            const float reference = load<float>(team + kSideReference);
            const float offset = load<float>(ctx.world() + kWorldOffset);
            const int8_t flag = load<int8_t>(team + (offset > reference ? kSideFlagPositive : kSideFlagNegative));
            choice = flag == 1 ? 0 : 1;
            break;
        }
        case 2: {
            const float firstSpeed = load<float>(owner_at(first) + kOwnerSpeed);
            const float secondSpeed = load<float>(owner_at(second) + kOwnerSpeed);
            choice = firstSpeed > secondSpeed ? 0 : 1;
            break;
        }
        default: return give_up();
    }

    const uint32_t chosen = player_at(context, static_cast<uint32_t>(choice == 0 ? first : second));
    const uint32_t other = player_at(context, static_cast<uint32_t>(choice == 0 ? second : first));
    const uint32_t owner = load<uint32_t>(chosen + kPlayerOwner);
    if (load<int8_t>(owner + kOwnerBlocked) == 1) return give_up();
    if (load<int8_t>(owner + kOwnerState) == 3) return give_up();
    const float limit = 6.0f * load<float>(team + kGoalLine) + load<float>(other + kPlayerX);
    if (load<int8_t>(team + (load<float>(chosen + kPlayerX) > limit ? kModeAhead : kModeBehind)) == 3) {
        return give_up();
    }

    // cost = level^2 * (|level - owner level| + 1)^2, as the original's chain of mul.l computes it (wrapping).
    const int32_t ownerLevel = load<int8_t>(load<uint32_t>(chosen + kPlayerOwner) + kOwnerLevel);
    const int32_t level = load<int8_t>(team + kLevel);
    const int32_t difference = level - ownerLevel;
    const uint32_t spread = static_cast<uint32_t>(difference >= 0 ? difference : ownerLevel - level) + 1;
    const uint32_t cost = static_cast<uint32_t>(level) * (spread * (static_cast<uint32_t>(level) * spread));
    uint32_t threshold;
    switch (load<int8_t>(team + kRotation)) {
        case 0: threshold = cost * 4 + 12; break;
        case 1: threshold = cost * 8 + 24; break;
        default: threshold = cost * 16 + 48; break;
    }
    if (!(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateBudget)) >= static_cast<int32_t>(threshold))) {
        return give_up();
    }
    store<int8_t>(team + kMarkSlot, choice);
    store<int32_t>(team + kHolder, load<int8_t>(chosen + 12));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C100848, team_update_codes, game::player::team_update_codes)
VS2_GAME_FUNCTION(0x0C100B2C, team_update_role_codes, game::player::team_update_role_codes)
VS2_GAME_FUNCTION(0x0C100DB2, team_choose_marked_pair, game::player::team_choose_marked_pair)
