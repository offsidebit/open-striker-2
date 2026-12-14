// The team's role tables: the role codes of its four role groups and the player who fills each role.
//
// The 16 role bytes at +0x82 come in four groups (3 at +0x82, 5 at +0x85, 3 at +0x8A, 5 at +0x8D); 16 bytes on, at
// +0x92, each role has the number of the team member playing it (-2 while nobody does).
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTableByteAsFloat = 0x0C0C96EA;  // player_table_byte_as_float(kind, row, column)

struct RoleGroup {
    uint32_t codes;          // offset of the group's role bytes in the team record
    uint32_t count;
    uint32_t formationCodes;  // where the formation keeps the group's slot codes
};

// In the order the game fills them.
constexpr RoleGroup kRoleGroups[] = {
    {0x8D, 5, 0x17E},
    {0x82, 3, 0x173},
    {0x8A, 3, 0x17B},
    {0x85, 5, 0x176},
};
constexpr uint32_t kRoleNumbers = 0x10;  // a role's player number is 16 bytes after its code

}  // namespace

// Rebuilds the team's role tables. Every member (from the team's word +0x04 to its last, +0x2C) first latches its
// role byte (AI +0x10 into +0x13). With formation roles (+0x7C clear) the role bytes are the formation's slot codes
// mapped through +0x121 and that is all. Otherwise they come from the fixed tables at 0C17AD38.. chosen by the shape
// bytes +0x7D, +0x7F, +0x80 and +0x81 (with a few swaps for shapes 3/4), the numbers are cleared, and the roles are
// filled in a fixed priority order: each takes the nearest member not yet placed, comparing the formation positions
// of role and member (player_table_byte_as_float, kinds 0 and 1, column 3). The member's AI latches the role (+0x13)
// and its number (low byte of AI +0x04) goes to every role whose byte is that role's code.
//
// The original keeps its working arrays in one stack frame and a long priority list runs into the next array; the
// arrays are therefore kept in the game's stack at the original offsets.
void team_build_role_tables(uint32_t team, ContextPointer context) {
    // Team record.
    constexpr uint32_t kTeamMembers = 0x04;     // 11 words: player numbers
    constexpr uint32_t kTeamLastMember = 0x2C;  // word: compared with the member index
    constexpr uint32_t kTeamFixedRoles = 0x7C;  // s8: 0 takes the roles from the formation
    constexpr uint32_t kShapeA = 0x7D, kShapeB = 0x7F, kShapeC = 0x80, kShapeD = 0x81;  // s8
    constexpr uint32_t kTeamCodeMembers = 0x150 - 47;  // + slot code: member byte (slot codes are slot + 47)
    // AI record.
    constexpr uint32_t kAiNumber = 0x04;        // word: its low byte is the player's number
    constexpr uint32_t kAiPlaced = 0x0F;        // s8: non-zero keeps the member out of the search
    constexpr uint32_t kAiRole = 0x10, kAiLatchedRole = 0x13;
    constexpr uint32_t kPlayerAi = 0xD00;
    // Fixed role tables, one row per shape value.
    constexpr uint32_t kGroupTableA = 0x0C17AD41;   // 5 bytes per row, by shape C - 3
    constexpr uint32_t kGroupTableB = 0x0C17AD38;   // 3 bytes per row, by shape A - 1
    constexpr uint32_t kGroupTableC = 0x0C17AD6E;   // 3 bytes per row, by shape B - 1
    constexpr uint32_t kGroupTableD1 = 0x0C17AD50;  // 5 bytes per row, by shape D - 3 (shape B 1)
    constexpr uint32_t kGroupTableD2 = 0x0C17AD5F;  // the same for the other shapes B
    // The original's stack frame: positions of the listed roles, of the members, the priority list and the placed
    // flags.
    constexpr uint32_t kRoleZ = 24, kRoleX = 68, kMemberZ = 112, kMemberX = 156, kPriority = 200, kPlaced = 212;
    constexpr uint32_t kFrameBytes = 256;  // r8-r13, fr12, pr and 224 bytes of locals

    constexpr int8_t kNone = -2;
    constexpr int32_t kMemberCount = 11;
    constexpr int32_t kPositionColumn = 3;
    constexpr float kFarAway = 500.0f;

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const auto member_ai = [&](uint32_t index) {
        return load<uint32_t>(ctx.player(load<int32_t>(team + kTeamMembers + 4 * index)) + kPlayerAi);
    };

    for (uint32_t index = load<uint32_t>(team + kTeamMembers);
         static_cast<int8_t>(index) <= load<int32_t>(team + kTeamLastMember); ++index) {
        const uint32_t ai = load<uint32_t>(ctx.player(static_cast<int8_t>(index)) + kPlayerAi);
        store<uint8_t>(ai + kAiLatchedRole, load<uint8_t>(ai + kAiRole));
    }

    if (load<int8_t>(team + kTeamFixedRoles) == 0) {
        for (const RoleGroup& group : kRoleGroups) {
            for (uint32_t j = 0; j < group.count; ++j) {
                int8_t code = load<int8_t>(team + group.formationCodes + j);
                if (code != kNone) code = load<int8_t>(team + kTeamCodeMembers + static_cast<uint32_t>(int32_t{code}));
                store<int8_t>(team + group.codes + j, code);
            }
        }
        return;
    }

    const auto row_of = [&](uint32_t shape, int32_t first) {
        return static_cast<int32_t>(static_cast<int8_t>(load<int8_t>(team + shape) - first));
    };
    const int32_t rowA = row_of(kShapeC, 3), rowB = row_of(kShapeA, 1);
    const int32_t rowC = row_of(kShapeB, 1), rowD = row_of(kShapeD, 3);
    const uint32_t sources[] = {
        kGroupTableA + static_cast<uint32_t>(5 * rowA),
        kGroupTableB + static_cast<uint32_t>(3 * rowB),
        kGroupTableC + static_cast<uint32_t>(3 * rowC),
    };
    for (uint32_t g = 0; g < 3; ++g) {
        const RoleGroup& group = kRoleGroups[g];
        for (uint32_t j = 0; j < group.count; ++j) {
            store<uint8_t>(team + group.codes + j, load<uint8_t>(sources[g] + j));
            store<int8_t>(team + group.codes + kRoleNumbers + j, kNone);
        }
    }
    {
        const RoleGroup& group = kRoleGroups[3];
        for (uint32_t j = 0; j < group.count; ++j) {
            const uint32_t source = load<int8_t>(team + kShapeB) == 1 ? kGroupTableD1 : kGroupTableD2;
            store<uint8_t>(team + group.codes + j, load<uint8_t>(source + static_cast<uint32_t>(5 * rowD) + j));
            store<int8_t>(team + group.codes + kRoleNumbers + j, kNone);
        }
    }

    // Swaps for the shapes C = 3 (byte offsets in the team record).
    const auto copy_role = [&](uint32_t to, uint32_t from) { store<uint8_t>(team + to, load<uint8_t>(team + from)); };
    if (load<int8_t>(team + kShapeC) == 3) {
        const int8_t swapShape = load<int8_t>(team + kShapeD);
        bool inner;
        if (swapShape == 3) {
            inner = load<int8_t>(team + kShapeB) == 1;
            if (!inner) {
                copy_role(0x8D, 0x8E);
                copy_role(0x91, 0x90);
            }
        } else if (swapShape == 4) {
            inner = load<int8_t>(team + kShapeB) != 1;
            if (!inner) {
                copy_role(0x8D, 0x85);
                copy_role(0x91, 0x89);
            }
        } else {
            inner = false;
            copy_role(0x8D, 0x85);
            copy_role(0x91, 0x89);
        }
        if (inner) {
            copy_role(0x8D, 0x86);
            copy_role(0x91, 0x88);
        }
    }

    // The priority list of roles to fill (role bytes).
    const uint32_t priority = frame[kPriority];
    int32_t listed = 0;
    const auto list_role = [&](uint32_t offset) {
        store<uint8_t>(priority + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(listed))),
                       load<uint8_t>(team + offset));
        ++listed;
    };
    const int8_t shapeC = load<int8_t>(team + kShapeC);
    if (shapeC == 3 || shapeC != 4) list_role(0x8F);
    list_role(0x8E);
    list_role(0x90);
    if (load<int8_t>(team + kShapeB) == 1) {
        list_role(0x8B);
    } else {
        list_role(0x8C);
        list_role(0x8A);
    }
    const int8_t shapeA = load<int8_t>(team + kShapeA);
    if (shapeA == 1) {
        list_role(0x83);
    } else {
        if (shapeA != 2) list_role(0x83);
        list_role(0x84);
        list_role(0x82);
    }
    const int8_t shapeD = load<int8_t>(team + kShapeD);
    const bool shapeBOne = load<int8_t>(team + kShapeB) == 1;
    const auto list_pair = [&](uint32_t first, uint32_t second) {
        list_role(first);
        list_role(second);
    };
    if (shapeD == 3) {
        if (shapeBOne)
            list_pair(0x86, 0x88);
        else
            list_role(0x87);
    } else if (shapeD == 4) {
        if (shapeBOne)
            list_role(0x87);
        else
            list_pair(0x88, 0x86);
    } else {
        if (shapeBOne)
            list_pair(0x88, 0x86);
        else
            list_role(0x87);
    }
    if (load<int8_t>(team + kShapeC) != 3) {
        list_role(0x8D);
        list_role(0x91);
    }
    const int8_t lastShapeD = load<int8_t>(team + kShapeD);
    if (lastShapeD == 5 || (lastShapeD == 4 && load<int8_t>(team + kShapeB) == 1)) {
        list_role(0x89);
        list_role(0x85);
    }
    const int32_t count = static_cast<int8_t>(listed);

    // Formation positions of the listed roles.
    const auto position = [&](uint32_t kind, int32_t row, uint32_t destination) {
        const PushedWords savedDestination{destination};
        const float value = call_game<float>(kTableByteAsFloat, kind, row, kPositionColumn);
        store<float>(destination, value);
    };
    for (int8_t k = 0; k < count; ++k) {
        const int32_t code = load<int8_t>(priority + static_cast<uint32_t>(int32_t{k}));
        position(0, code, frame[kRoleX + 4 * static_cast<uint32_t>(int32_t{k})]);
        position(1, code, frame[kRoleZ + 4 * static_cast<uint32_t>(int32_t{k})]);
    }
    // Formation positions and placed flags of the members 1..10.
    for (int8_t i = 1; i < kMemberCount; ++i) {
        const uint32_t ai = member_ai(static_cast<uint32_t>(int32_t{i}));
        const int32_t role = load<int8_t>(ai + kAiRole);
        position(0, role, frame[kMemberX + 4 * static_cast<uint32_t>(int32_t{i})]);
        position(1, role, frame[kMemberZ + 4 * static_cast<uint32_t>(int32_t{i})]);
        store<uint8_t>(frame[kPlaced + static_cast<uint32_t>(int32_t{i})], load<uint8_t>(ai + kAiPlaced));
    }

    // Each listed role, in order, takes the nearest member not yet placed.
    for (int8_t k = 0; k < count; ++k) {
        const float roleX = load<float>(frame[kRoleX + 4 * static_cast<uint32_t>(int32_t{k})]);
        const float roleZ = load<float>(frame[kRoleZ + 4 * static_cast<uint32_t>(int32_t{k})]);
        float best = kFarAway;
        int8_t chosen = kNone;
        for (int8_t i = 1; i < kMemberCount; ++i) {
            const uint32_t slot = 4 * static_cast<uint32_t>(int32_t{i});
            const float distance = planar_distance(roleX - load<float>(frame[kMemberX + slot]),
                                                   roleZ - load<float>(frame[kMemberZ + slot]));
            if (load<int8_t>(frame[kPlaced + static_cast<uint32_t>(int32_t{i})]) == 0 && best > distance) {
                best = distance;
                chosen = i;
            }
        }
        store<uint8_t>(frame[kPlaced] + static_cast<uint32_t>(int32_t{chosen}), 1);
        const uint32_t ai = member_ai(static_cast<uint32_t>(int32_t{chosen}));
        const int8_t code = load<int8_t>(priority + static_cast<uint32_t>(int32_t{k}));
        store<int8_t>(ai + kAiLatchedRole, code);
        for (const RoleGroup& group : kRoleGroups) {
            for (uint32_t j = 0; j < group.count; ++j) {
                if (load<int8_t>(team + group.codes + j) != code) continue;
                store<uint8_t>(team + group.codes + kRoleNumbers + j,
                               static_cast<uint8_t>(load<uint32_t>(ai + kAiNumber)));
            }
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FDEB8, team_build_role_tables, game::player::team_build_role_tables)
