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

// Locals of the original's frame (after six saved registers, fr14/fr15 and the return address).
constexpr uint32_t kSlot0 = 0;                 // word: probe record, then the heading
constexpr uint32_t kResultY = 4;
constexpr uint32_t kResultYGroup = 8;          // y of the single-group-kind path
constexpr uint32_t kSlot12 = 12;               // word: first group, then the second group's matrix offset
constexpr uint32_t kResultZ = 16, kResultX = 20;
constexpr uint32_t kGroupX = 24, kGroupZ = 28; // point of the single-group-kind path
constexpr uint32_t kSecondX = 32, kSecondZ = 36, kFirstX = 40, kFirstZ = 44, kSecondY = 48, kFirstY = 52;
constexpr uint32_t kStaged = 56;               // x, y, z on their way between the matrix and the result

// The descriptor's offset, mirrored in x (or, for the near kind, pulled in and mirrored in y).
vu::Vec4 descriptor_offset(uint32_t descriptor, float sign, bool nearKind) {
    const float x = load<float>(descriptor + kDescriptorOffset);
    const float y = load<float>(descriptor + kDescriptorOffset + 4);
    const float z = load<float>(descriptor + kDescriptorOffset + 8);
    if (nearKind) return {x + kNearPull, sign * y, z, 1.0f};
    return {sign * x, y, z, 1.0f};
}

// XMTRX = identity with the translation staged at kStaged.
void place_at_staged(const GuestFrame& frame) {
    vu::load_identity();
    float* m = math::current_matrix();
    m[12] = load<float>(frame[kStaged]);
    m[13] = load<float>(frame[kStaged + 4]);
    m[14] = load<float>(frame[kStaged + 8]);
}

// The translation column of XMTRX staged, then copied to (x, y, z).
void store_translation(const GuestFrame& frame, uint32_t x, uint32_t y, uint32_t z) {
    const float* m = math::current_matrix();
    store<float>(frame[kStaged + 8], m[14]);
    store<float>(frame[kStaged + 4], m[13]);
    store<float>(frame[kStaged], m[12]);
    store<float>(frame[x], load<float>(frame[kStaged]));
    store<float>(frame[y], load<float>(frame[kStaged + 4]));
    store<float>(frame[z], load<float>(frame[kStaged + 8]));
}

void stage(const GuestFrame& frame, uint32_t x, uint32_t y, uint32_t z) {
    store<float>(frame[kStaged], load<float>(frame[x]));
    store<float>(frame[kStaged + 4], load<float>(frame[y]));
    store<float>(frame[kStaged + 8], load<float>(frame[z]));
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
    GuestFrame frame(104);   // r8..r13, fr14, fr15, pr and 68 bytes of locals

    const bool mirrored = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) == 1;
    const float sign = mirrored ? -1.0f : 1.0f;
    uint32_t kind = load<uint32_t>(descriptor + kDescriptorKind);
    if (mirrored) kind = load<uint32_t>(kMirroredKinds + 4 * kind);

    if (kind == kFixedGroupKindA || kind == kFixedGroupKindB) {
        // A fixed group, turned to the player's heading rather than the group's own orientation.
        const uint32_t group = kind == kFixedGroupKindA ? kGroupForKindA : kGroupForKindB;
        uint32_t source;
        if (!group_posed(player, group)) {
            store<uint32_t>(frame[kSlot0], load<uint32_t>(ctx + kContextProbe));
            pose_probe(player, group);
            source = load<uint32_t>(frame[kSlot0]) + kPoseGroups + (group << kGroupShift);
        } else {
            source = player + kPoseGroups + (group << kGroupShift);
        }
        call::vec_copy_xyz_0x30(source, guest_ref<float>(frame[kGroupX]), guest_ref<float>(frame[kResultYGroup]),
                                guest_ref<float>(frame[kGroupZ]));
        store<uint32_t>(frame[kSlot0], load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
        stage(frame, kGroupX, kResultYGroup, kGroupZ);
        place_at_staged(frame);
        math::rotate_current_y(load<uint32_t>(frame[kSlot0]));
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, false);
        vu::translate(offset.x, offset.y, offset.z);
        store_translation(frame, kGroupX, kResultYGroup, kGroupZ);
        if (kMinHeight > load<float>(frame[kResultYGroup])) store<float>(frame[kResultYGroup], kMinHeight);
        call::match_ring_begin_at_point(load<uint32_t>(ctx + kContextWorld), load<float>(frame[kGroupX]),
                  load<float>(frame[kResultYGroup]), load<float>(frame[kGroupZ]));
        return 1;
    }

    // Other kinds name one group or two (whose midpoint is used, turned to the direction from the first to the
    // second).
    const uint32_t pair = kGroupPairs + 8 * kind;
    store<uint32_t>(frame[kSlot12], load<uint32_t>(pair));
    store<uint32_t>(frame[kSlot0], load<uint32_t>(pair + 4));
    const uint32_t second = load<uint32_t>(pair + 4);
    const uint32_t firstOffset = load<uint32_t>(frame[kSlot12]) << kGroupShift;
    if (load<uint32_t>(frame[kSlot12]) == second) {
        // The group's own matrix, translated by the offset.
        if (group_posed(player, load<uint32_t>(frame[kSlot12]))) {
            vu::load_matrix(player + kPoseGroups + firstOffset);
        } else {
            store<uint32_t>(frame[kSlot0], load<uint32_t>(ctx + kContextProbe));
            pose_probe(player, load<uint32_t>(frame[kSlot12]));
            vu::load_matrix(load<uint32_t>(frame[kSlot0]) + kPoseGroups + firstOffset);
        }
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, kind == kKindNear);
        vu::set_column(3, vu::transform(offset));
        store_translation(frame, kResultX, kResultY, kResultZ);
    } else {
        store<uint32_t>(frame[kSlot12], second << kGroupShift);
        uint32_t record = player;
        if (!group_posed(player, load<uint32_t>(frame[kSlot0]))) {
            record = load<uint32_t>(ctx + kContextProbe);
            pose_probe(player, load<uint32_t>(frame[kSlot0]));
        }
        call::vec_copy_xyz_0x30(record + kPoseGroups + firstOffset, guest_ref<float>(frame[kFirstX]),
                                guest_ref<float>(frame[kFirstY]), guest_ref<float>(frame[kFirstZ]));
        call::vec_copy_xyz_0x30(record + kPoseGroups + load<uint32_t>(frame[kSlot12]), guest_ref<float>(frame[kSecondX]),
                                guest_ref<float>(frame[kSecondY]), guest_ref<float>(frame[kSecondZ]));
        const float dz = load<float>(frame[kSecondZ]) - load<float>(frame[kFirstZ]);
        const float dx = load<float>(frame[kSecondX]) - load<float>(frame[kFirstX]);
        store<uint32_t>(frame[kSlot0], static_cast<uint16_t>(static_cast<int16_t>(call::math_atan2_fixed(dx, dz))));
        constexpr float kTwo = 2.0f;
        store<float>(frame[kResultZ], (load<float>(frame[kFirstZ]) + load<float>(frame[kSecondZ])) / kTwo);
        store<float>(frame[kResultX], (load<float>(frame[kFirstX]) + load<float>(frame[kSecondX])) / kTwo);
        store<float>(frame[kResultY], (load<float>(frame[kFirstY]) + load<float>(frame[kSecondY])) / kTwo);
        stage(frame, kResultX, kResultY, kResultZ);
        place_at_staged(frame);
        math::rotate_current_y(load<uint32_t>(frame[kSlot0]));
        const vu::Vec4 offset = descriptor_offset(descriptor, sign, false);
        vu::translate(offset.x, offset.y, offset.z);
        store_translation(frame, kResultX, kResultY, kResultZ);
    }
    if (kMinHeight > load<float>(frame[kResultY])) store<float>(frame[kResultY], kMinHeight);
    call::match_ring_begin_at_point(load<uint32_t>(ctx + kContextWorld), load<float>(frame[kResultX]),
              load<float>(frame[kResultY]), load<float>(frame[kResultZ]));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C066FB2, ai_start_move_probe_target, game::player::start_move_probe_target)
