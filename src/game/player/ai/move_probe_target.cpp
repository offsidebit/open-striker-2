// The target point of a move whose descriptor names a body part: the event ring is started at a point offset from
// one of the player's pose groups (or from the midpoint of two), in that group's frame.
//
// A player's pose groups are 64-byte matrices from +1920 (translation at +48/+52/+56). A group already posed for
// this frame (its bit of the mask table 0C1939F8 set in the player's +32) is read from the player itself; otherwise
// the animation probe (the context's +296 record, same layout) is posed at the player's animation time first.
//
// The matrix work happens in XMTRX, built and multiplied exactly as the original's inline sequences do; the
// match_ring_begin_at_point call only takes the point (fr4..fr6), so no other float register is handed over.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "match/functions.h"
#include "math/current_matrix.h"
#include "math/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kGroupMasks = 0x0C1939F8;   // word per pose group: its bit in the posed mask
constexpr uint32_t kGroupPairs = 0x0C1929E0;   // two words per move kind: its first and second pose group
constexpr uint32_t kMirroredKinds = 0x0C192AF0; // word per move kind: the kind used when the player is mirrored

constexpr uint32_t kContextWorld = 4;          // word: the world record, which holds the event ring
constexpr uint32_t kContextProbe = 296;        // word: the animation probe record

constexpr uint32_t kPlayerFlags = 24;          // word: bit 1 mirrors the move
constexpr uint32_t kPlayerPosed = 32;          // word: pose groups already posed
constexpr uint32_t kPlayerHeading = 44;        // word: binary angle in the low 16 bits
constexpr uint32_t kPlayerAnimTime = 1184;     // float
constexpr uint32_t kPoseGroups = 1920;         // 64-byte group matrices
constexpr uint32_t kGroupShift = 6;

constexpr uint32_t kDescriptorKind = 100;      // word: move kind
constexpr uint32_t kDescriptorOffset = 104;    // x, y, z in the group's frame

constexpr uint32_t kFixedGroupKindA = 12, kFixedGroupKindB = 16;   // kinds aimed at one fixed group
constexpr uint32_t kGroupForKindA = 20, kGroupForKindB = 21;
constexpr uint32_t kKindNear = 2;              // its x offset is pulled in by 0.03 and its y offset mirrored
constexpr float kNearPull = -0x1.eb851ep-6f;   // game value -0.0299999993 (0xBCF5C28F)
constexpr float kMinHeight = 0x1.d3458cp-4f;   // game value 0.11408 (0x3DE9A2C6)

struct Point {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// The descriptor's offset, mirrored in x (or, for the near kind, pulled in and mirrored in y).
vu::Vec4 descriptor_offset(uint32_t descriptor, float sign, bool nearKind) {
    const float x = load<float>(descriptor + kDescriptorOffset);
    const float y = load<float>(descriptor + kDescriptorOffset + 4);
    const float z = load<float>(descriptor + kDescriptorOffset + 8);
    if (nearKind) return {x + kNearPull, sign * y, z, 1.0f};
    return {sign * x, y, z, 1.0f};
}

// The current matrix = identity moved to `point`.
void place_at(const Point& point) {
    vu::load_identity();
    float* m = math::current_matrix();
    m[12] = point.x;
    m[13] = point.y;
    m[14] = point.z;
}

Point current_translation() {
    const float* m = math::current_matrix();
    return {m[12], m[13], m[14]};
}

Point group_position(uint32_t record, uint32_t group) {
    Point point;
    call::vec_copy_xyz_0x30(record + kPoseGroups + (group << kGroupShift), point.x, point.y, point.z);
    return point;
}

bool group_posed(uint32_t player, uint32_t group) {
    return (load<uint32_t>(player + kPlayerPosed) & load<uint32_t>(kGroupMasks + 4 * group)) != 0;
}

void pose_probe(uint32_t player, uint32_t group) {
    call::player_probe_pose(player, load<uint32_t>(kGroupMasks + 4 * group), load<float>(player + kPlayerAnimTime));
}

}  // namespace

// ai_start_move_probe_target(player, descriptor): always 1.
int32_t start_move_probe_target(uint32_t player, uint32_t descriptor, ContextPointer context) {
    vu::require_single_moves("ai_start_move_probe_target entered with FPSCR.SZ=1");
    const uint32_t ctx = context.address;

    const bool mirrored = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) == 1;
    const float sign = mirrored ? -1.0f : 1.0f;
    uint32_t kind = load<uint32_t>(descriptor + kDescriptorKind);
    if (mirrored) kind = load<uint32_t>(kMirroredKinds + 4 * kind);

    const auto begin_at = [&](const Point& point) {
        call::match_ring_begin_at_point(load<uint32_t>(ctx + kContextWorld), point.x,
                                        kMinHeight > point.y ? kMinHeight : point.y, point.z);
    };

    if (kind == kFixedGroupKindA || kind == kFixedGroupKindB) {
        // A fixed group, turned to the player's heading rather than the group's own orientation.
        const uint32_t group = kind == kFixedGroupKindA ? kGroupForKindA : kGroupForKindB;
        uint32_t record = player;
        if (!group_posed(player, group)) {
            record = load<uint32_t>(ctx + kContextProbe);
            pose_probe(player, group);
        }
        place_at(group_position(record, group));
        math::rotate_current_y(load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, false);
        vu::translate(offset.x, offset.y, offset.z);
        begin_at(current_translation());
        return 1;
    }

    // Other kinds name one group or two (whose midpoint is used, turned to the direction from the first to the
    // second).
    const uint32_t pair = kGroupPairs + 8 * kind;
    const uint32_t first = load<uint32_t>(pair), second = load<uint32_t>(pair + 4);
    uint32_t record = player;
    if (!group_posed(player, second)) {
        record = load<uint32_t>(ctx + kContextProbe);
        pose_probe(player, second);
    }
    if (first == second) {
        // The group's own matrix, translated by the offset.
        vu::load_matrix(record + kPoseGroups + (first << kGroupShift));
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, kind == kKindNear);
        vu::set_column(3, vu::transform(offset));
    } else {
        const Point from = group_position(record, first), to = group_position(record, second);
        const uint32_t heading = static_cast<uint16_t>(call::math_atan2_fixed(to.x - from.x, to.z - from.z));
        place_at({(from.x + to.x) / 2.0f, (from.y + to.y) / 2.0f, (from.z + to.z) / 2.0f});
        math::rotate_current_y(heading);
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, false);
        vu::translate(offset.x, offset.y, offset.z);
    }
    begin_at(current_translation());
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C066FB2, ai_start_move_probe_target, game::player::start_move_probe_target)
