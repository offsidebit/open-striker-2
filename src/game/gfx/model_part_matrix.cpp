// Matrix set-up for the parts of a player model: placing the current matrix (XMTRX) at a part's position and
// turning it by the model's heading and the part's three 16-bit angles, and storing or applying the result.
//
// The rotations are the library's inline `fsca` + two `ftrv` sequences (gfx/vector_unit.h); the matrix stack
// operations are called as game functions.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::gfx {
namespace {

using math::fsca_sin_cos;
using math::SineCosine;

constexpr uint32_t kMatrixPush = 0x0C0297D0;
constexpr uint32_t kMatrixPop = 0x0C029780;
constexpr uint32_t kMatrixInvertRigid = 0x0C029890;
constexpr uint32_t kMatrixTranslate = 0x0C029F60;   // gfx_mtx_translate(vec3)

// Offsets in the model record.
constexpr uint32_t kHeading = 44;           // word: binary angle (low 16 bits used)
constexpr uint32_t kHeadingOffset = 52;     // word added to the heading
constexpr uint32_t kPitch = 56;             // word: binary angle about X
constexpr uint32_t kPosition = 680;         // three floats
constexpr uint32_t kPartAngles = 764;       // three s16 angles: about Z, Y, X

void rotate_x(uint32_t angle) {
    const SineCosine r = fsca_sin_cos(angle);
    vector_unit::rotate_x(r.sin, r.cos);
}
void rotate_y(uint32_t angle) {
    const SineCosine r = fsca_sin_cos(angle);
    vector_unit::rotate_y(r.sin, r.cos);
}
void rotate_z(uint32_t angle) {
    const SineCosine r = fsca_sin_cos(angle);
    vector_unit::rotate_z(r.sin, r.cos);
}

// current = current * Translate(current^-1 * position): the position, given in the space the current matrix maps
// to, is taken back through the rigid inverse and applied as a translation. `local` is a 12-byte scratch vector
// in the caller's frame.
void translate_to_position(uint32_t record, uint32_t local) {
    call_game(kMatrixPush, 0);
    call_game(kMatrixInvertRigid);
    const uint32_t p = record + kPosition;
    const vector_unit::Vec4 t = vector_unit::transform({load<float>(p), load<float>(p + 4), load<float>(p + 8), 1.0f});
    store<float>(local + 8, t.z);
    store<float>(local + 4, t.y);
    store<float>(local + 0, t.x);
    call_game(kMatrixPop, 1);
    call_game(kMatrixTranslate, local);
}

// The part's own angles: about Z, then Y, then X.
void rotate_by_part_angles(uint32_t record) {
    const uint32_t angles = record + kPartAngles;
    rotate_z(static_cast<uint32_t>(load<int16_t>(angles + 0)));
    rotate_y(static_cast<uint32_t>(load<int16_t>(angles + 2)));
    rotate_x(static_cast<uint32_t>(load<int16_t>(angles + 4)));
}

// Another joint's three u16 angles at `angles`: about Z, then Y, then X.
void rotate_by_joint_angles(uint32_t angles) {
    rotate_z(load<uint16_t>(angles + 0));
    rotate_y(load<uint16_t>(angles + 2));
    rotate_x(load<uint16_t>(angles + 4));
}

// XMTRX's translation (column 3, first three elements) as three floats at `destination`.
void store_translation(uint32_t destination) {
    for (int r = 0; r < 3; ++r) store<uint32_t>(destination + 4 * r, g_cpu.xf.u[12 + r]);
}

// XMTRX's 3x3 rotation as three rows of three floats 16 bytes apart (the columns of XMTRX) at `destination`.
void store_basis(uint32_t destination) {
    constexpr uint32_t kBasisStride = 16;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) store<uint32_t>(destination + kBasisStride * c + 4 * r, g_cpu.xf.u[4 * c + r]);
}

}  // namespace

// Places the current matrix at the model's position, then turns it by heading + heading offset about Y, by the
// pitch about X and by the part angles.
void model_part_mtx_heading_pitch(uint32_t record) {
    vector_unit::require_single_moves("model_part_mtx_heading_pitch entered with FPSCR.SZ=1");
    GuestFrame frame(20);   // r13, pr and the 12-byte vector
    translate_to_position(record, frame[0]);
    rotate_y(load<uint32_t>(record + kHeadingOffset) + load<uint32_t>(record + kHeading));
    rotate_x(load<uint32_t>(record + kPitch));
    rotate_by_part_angles(record);
}

// Same without the heading offset and the pitch.
void model_part_mtx_heading(uint32_t record) {
    vector_unit::require_single_moves("model_part_mtx_heading entered with FPSCR.SZ=1");
    GuestFrame frame(20);   // r13, pr and the 12-byte vector
    translate_to_position(record, frame[0]);
    rotate_y(load<uint32_t>(record + kHeading));
    rotate_by_part_angles(record);
}

// Computes two of the model's points in the space of the current matrix, without changing it: under a pushed
// matrix translated to the model's anchor (x +1136, y +3484, z +1144) and turned by the heading, the points at
// +188 and +200, taken relative to the reference x (+128) and z (+136), are transformed and stored at +740 and
// +752 (x, y, z each).
void model_part_points_to_view(uint32_t record) {
    vector_unit::require_single_moves("model_part_points_to_view entered with FPSCR.SZ=1");
    constexpr uint32_t kReferenceX = 128, kReferenceZ = 136;
    constexpr uint32_t kAnchorX = 1136, kAnchorY = 3484, kAnchorZ = 1144;
    constexpr uint32_t kPoints = 188, kResults = 740, kPointBytes = 12;
    constexpr int kPointCount = 2;
    GuestFrame frame(48);   // r11-r13, fr14, fr15, pr and 24 bytes of locals
    const float referenceX = load<float>(record + kReferenceX);
    const float referenceZ = load<float>(record + kReferenceZ);
    call_game(kMatrixPush, 0);
    const vector_unit::Vec4 anchor = vector_unit::transform(
        {load<float>(record + kAnchorX), load<float>(record + kAnchorY), load<float>(record + kAnchorZ), 1.0f});
    vector_unit::set_column(3, anchor);
    rotate_y(load<uint32_t>(record + kHeading));
    for (int i = 0; i < kPointCount; ++i) {
        const uint32_t point = record + kPoints + kPointBytes * i;
        const float x = load<float>(point) - referenceX;
        const float y = load<float>(point + 4);
        const float z = load<float>(point + 8) - referenceZ;
        const vector_unit::Vec4 v = vector_unit::transform({x, y, z, 1.0f});
        const uint32_t result = record + kResults + kPointBytes * i;
        store<float>(result + 8, v.z);
        store<float>(result + 4, v.y);
        store<float>(result + 0, v.x);
    }
    call_game(kMatrixPop, 1);
}

// Turns the current matrix by the part's angles at +818 (about Z), +820 (Y) and +822 (X) and a quarter turn back
// about Z, then stores its 3x3 rotation at +2432 as three rows of three floats 16 bytes apart (the columns of
// XMTRX). Returns the address of the stored rotation.
uint32_t model_rotate_part_store_basis(uint32_t record) {
    vector_unit::require_single_moves("model_rotate_part_store_basis entered with FPSCR.SZ=1");
    constexpr uint32_t kAngleZ = 818, kAngleY = 820, kAngleX = 822;
    constexpr int16_t kQuarterTurnBack = -16383;
    constexpr uint32_t kBasis = 2432;
    rotate_z(load<uint16_t>(record + kAngleZ));
    rotate_y(load<uint16_t>(record + kAngleY));
    rotate_x(load<uint16_t>(record + kAngleX));
    rotate_z(static_cast<uint32_t>(kQuarterTurnBack));
    const uint32_t basis = record + kBasis;
    store_basis(basis);
    return basis;
}

// Aims the model's upper points at its look target and places all its points (from model_draw_parts_by_flags).
//
// While bit 0x80 of the flags (+24) is set the wanted look angles are worked out: the yaw (+60) is the bearing of
// the target (x +1232, z +1240) from the model's position (+680) less the heading (+44) and the rest yaw (s16
// +766, offset by half a turn), clamped to +-6371; the pitch (+64) is minus the elevation of the target height
// (+1236) / 2 over the horizontal distance, less the rest pitch (s16 +768, offset by a quarter turn), clamped to
// 0..1820 - only for target kind 25 (+1228) with a height of at least 2, otherwise 0. Without the bit both are 0.
// The look angles (+52, +56) then follow: copied when flag 0x40 is set, else stepped toward the wanted ones by
// 1.5 x the frame step (half that for the pitch) with s16_step_toward.
//
// The five points at +128 (relative to the first one's x and z) are placed at the anchor (+1136, +3484, +1144)
// turned by the heading and stored at +680. The last four of them are then turned about the first by the look
// yaw and pitch, in place. The current matrix is left as it was.
void model_place_points_look_at(uint32_t record, ContextPointer context) {
    vector_unit::require_single_moves("model_place_points_look_at entered with FPSCR.SZ=1");
    constexpr uint32_t kFlags = 24, kLookAtTarget = 0x80, kSnapLook = 0x40;
    constexpr uint32_t kTargetKind = 1228, kTargetX = 1232, kTargetHeight = 1236, kTargetZ = 1240;
    constexpr int32_t kKindWithHeight = 25;
    constexpr float kMinimumHeight = 2.0f;   // fldi1 + fadd
    constexpr float kNearlyZero = 0x1.ad7f28p-24f;   // 0x33D6BF94, just below 1e-7
    constexpr float kHalf = 0.5f;
    constexpr uint32_t kWantedYaw = 60, kWantedPitch = 64;
    constexpr uint32_t kRestYaw = 766, kRestPitch = 768;   // s16 angles
    constexpr int32_t kQuarterTurn = 16383, kHalfTurnBack = -32768;
    constexpr int32_t kMaxYaw = 6371, kMaxPitch = 1820;
    constexpr uint32_t kFrameStep = 0x0C29E120;            // word: time elapsed this tick
    constexpr float kLookRate = 1.5f;
    constexpr uint32_t kStepToward = 0x0C05ABAA;           // s16_step_toward(value, target, step)
    constexpr uint32_t kPoints = 128, kAnchorX = 1136, kAnchorY = 3484, kAnchorZ = 1144;
    constexpr uint32_t kPointBytes = 12;
    constexpr int kPointCount = 5;

    GuestFrame frame(84);   // r8-r13, fr13, fr14, pr and 48 bytes of locals
    const auto atan2 = [&](float a, float b) {
        return static_cast<int16_t>(context_angle(context.address, a, b));
    };
    const uint32_t position = record + kPosition;

    if ((load<uint32_t>(record + kFlags) & kLookAtTarget) != kLookAtTarget) {
        store<int32_t>(record + kWantedYaw, 0);
        store<int32_t>(record + kWantedPitch, 0);
    } else {
        if (load<int32_t>(record + kTargetKind) != kKindWithHeight ||
            kMinimumHeight > load<float>(record + kTargetHeight)) {
            store<int32_t>(record + kWantedPitch, 0);
        } else {
            const float dx = load<float>(position) - load<float>(record + kTargetX);
            const float dz = load<float>(position + 8) - load<float>(record + kTargetZ);
            const float squared = dx * dx + dz * dz;
            // The original computes the same sum a second time before the square root.
            const float distance = kNearlyZero > squared ? 0.0f : std::sqrt(squared);
            const int16_t elevation = atan2(distance, load<float>(record + kTargetHeight) * kHalf);
            const int16_t pitch = static_cast<int16_t>(static_cast<uint32_t>(elevation) -
                                                       static_cast<uint32_t>(load<int16_t>(record + kRestPitch)) +
                                                       kQuarterTurn);
            const int32_t clamped = pitch < 0 ? 0 : (pitch > kMaxPitch ? kMaxPitch : pitch);
            store<int32_t>(record + kWantedPitch, -clamped);
        }
        const float dx = load<float>(record + kTargetX) - load<float>(position);
        const float dz = load<float>(record + kTargetZ) - load<float>(position + 8);
        const int16_t bearing = atan2(dx, dz);
        const uint32_t rest = static_cast<uint32_t>(load<int16_t>(record + kRestYaw) + kHalfTurnBack);
        const uint32_t heading = load<uint32_t>(record + kHeading);
        const int16_t yaw = static_cast<int16_t>(static_cast<uint32_t>(bearing) - heading - rest);
        store<int32_t>(record + kWantedYaw, yaw < -kMaxYaw ? -kMaxYaw : (yaw > kMaxYaw ? kMaxYaw : yaw));
    }

    if ((load<uint32_t>(record + kFlags) & kSnapLook) == kSnapLook) {
        store<uint32_t>(record + kHeadingOffset, load<uint32_t>(record + kWantedYaw));
        store<uint32_t>(record + kPitch, load<uint32_t>(record + kWantedPitch));
    } else {
        const uint32_t step = op_ftrc(static_cast<float>(load<int32_t>(kFrameStep)) * kLookRate) & 0xFFFF;
        const auto step_toward = [&](uint32_t angle, uint32_t wanted, uint32_t by) {
            const int16_t value = static_cast<int16_t>(
                call_game<int32_t>(kStepToward, load<uint32_t>(record + angle), load<uint32_t>(record + wanted), by));
            store<int32_t>(record + angle, value);
        };
        step_toward(kHeadingOffset, kWantedYaw, step);
        step_toward(kPitch, kWantedPitch, step >> 1);
    }

    const float referenceX = load<float>(record + kPoints), referenceZ = load<float>(record + kPoints + 8);
    call_game(kMatrixPush, 0);
    vector_unit::set_column(3, vector_unit::transform({load<float>(record + kAnchorX), load<float>(record + kAnchorY),
                                                       load<float>(record + kAnchorZ), 1.0f}));
    rotate_y(load<uint32_t>(record + kHeading));
    for (int i = 0; i < kPointCount; ++i) {
        const uint32_t point = record + kPoints + kPointBytes * i;
        const float x = load<float>(point) - referenceX;
        const float y = load<float>(point + 4);
        const float z = load<float>(point + 8) - referenceZ;
        const vector_unit::Vec4 v = vector_unit::transform({x, y, z, 1.0f});
        const uint32_t placed = position + kPointBytes * i;
        store<float>(placed + 8, v.z);
        store<float>(placed + 4, v.y);
        store<float>(placed + 0, v.x);
    }
    call_game(kMatrixPop, 1);

    // About the first point, turned by the heading: each other point is taken into that space, turned by the look
    // angles and stored back.
    call_game(kMatrixPush, 0);
    translate_to_position(record, frame[36]);
    rotate_y(load<uint32_t>(record + kHeading));
    for (int i = 1; i < kPointCount; ++i) {
        const uint32_t point = position + kPointBytes * i;
        const vector_unit::Vec4 p = {load<float>(point), load<float>(point + 4), load<float>(point + 8), 1.0f};
        call_game(kMatrixPush, 0);
        call_game(kMatrixInvertRigid);
        const vector_unit::Vec4 local = vector_unit::transform(p);
        call_game(kMatrixPop, 1);
        call_game(kMatrixPush, 0);
        rotate_y(load<uint32_t>(record + kHeadingOffset));
        rotate_x(load<uint32_t>(record + kPitch));
        const vector_unit::Vec4 turned = vector_unit::transform({local.x, local.y, local.z, 1.0f});
        store<float>(point + 8, turned.z);
        store<float>(point + 4, turned.y);
        store<float>(point + 0, turned.x);
        call_game(kMatrixPop, 1);
    }
    call_game(kMatrixPop, 1);
}

// Updates the matrices the drawing of a model's parts needs, by the part flags of its record (word +24 bit 0x4000: the
// model is drawn; word +32: which parts). From the identity, model_place_points_look_at and
// model_part_mtx_heading_pitch place the body, whose translation is kept at +2992. For the parts of the upper group
// (+32 & 0xFFFC0000) that translation is also kept at +1968, and under a pushed matrix turned by the angles at +770 and
// aimed at the point +692: the bases of two joints (angles +848; angles +854 after a shift along X by +3756, whose
// translation goes to +2928) are stored at +1920 and +2880, the optional part of bits 0x30000000 (sub_0c0a8e62) leaves
// its full matrix at +3008 translated to (+3516, +3524) when bit 0x10000000 is set, and the two arms (kinds 3,
// 0x0F800000, and 4, 0x007C0000) are placed by model_solve_arm, each under its own pushed matrix. For the lower group
// (+32 & 0x8003FE00), from the identity again, model_part_points_to_view and model_part_mtx_heading place it
// (translation kept at +2480), model_rotate_part_store_basis stores its basis, and the two legs (kinds 5,
// 0x0001E000, and 6, 0x1E00) are placed by model_solve_leg. The matrix pushed first is popped at the end.
void model_draw_parts_by_flags(uint32_t record) {
    vector_unit::require_single_moves("model_draw_parts_by_flags entered with FPSCR.SZ=1");
    constexpr uint32_t kUpdateTransformCache = 0x0C0AA80A;
    constexpr uint32_t kBodyPlacement = 0x0C0AA9DC;       // model_place_points_look_at(record)
    constexpr uint32_t kBodyPartMatrix = 0x0C0AAE9C;      // model_part_mtx_heading_pitch
    constexpr uint32_t kAimAtPoint = 0x0C0A9E8A;          // mtx_transform_point_xf(point, out distance)
    constexpr uint32_t kOptionalPart = 0x0C0A8E62;        // model_build_head_matrix(record)
    constexpr uint32_t kSolveArm = 0x0C0A987E;            // model_solve_arm(record, kind)
    constexpr uint32_t kLowerPoints = 0x0C0AADB2, kLowerMatrix = 0x0C0AAFBC, kLowerBasis = 0x0C0A91C4;
    constexpr uint32_t kSolveLeg = 0x0C0A92A8;            // model_solve_leg(record, kind)
    constexpr uint32_t kDrawFlags = 24, kPartFlags = 32;
    constexpr uint32_t kDrawn = 0x4000;
    constexpr uint32_t kUpperParts = 0xFFFC0000, kOptional = 0x30000000, kOptionalPlaced = 0x10000000;
    constexpr uint32_t kArmA = 0x0F800000, kArmB = 0x007C0000;
    constexpr uint32_t kLowerParts = 0x8003FE00, kLegA = 0x0001E000, kLegB = 0x00001E00;
    constexpr uint32_t kBodyTranslation = 2992, kUpperTranslation = 1968, kUpperAngles = 770, kAimPoint = 692;
    constexpr uint32_t kJointAAngles = 848, kJointABasis = 1920;
    constexpr uint32_t kJointBShift = 3756, kJointBTranslation = 2928, kJointBAngles = 854, kJointBBasis = 2880;
    constexpr uint32_t kOptionalPosition = 3516, kOptionalMatrixCopy = 3008;
    constexpr uint32_t kLowerTranslation = 2480;
    auto flags = [record] { return load<uint32_t>(record + kPartFlags); };   // re-read at every test, as the original

    GuestFrame frame(32);   // r10-r13, fr15, pr and 8 bytes of locals (the aim distance at +0)
    call_game(kUpdateTransformCache, record);
    if ((load<uint32_t>(record + kDrawFlags) & kDrawn) != kDrawn) return;
    call_game(kMatrixPush, 0);
    vector_unit::load_identity();
    call_game(kBodyPlacement, record);
    call_game(kBodyPartMatrix, record);
    store_translation(record + kBodyTranslation);
    if (flags() & kUpperParts) {
        store_translation(record + kUpperTranslation);
        call_game(kMatrixPush, 0);
        rotate_by_joint_angles(record + kUpperAngles);
        call_game(kAimAtPoint, record + kAimPoint, frame[0]);

        call_game(kMatrixPush, 0);
        rotate_by_joint_angles(record + kJointAAngles);
        store_basis(record + kJointABasis);
        call_game(kMatrixPop, 1);

        call_game(kMatrixPush, 0);
        vector_unit::set_column(3, vector_unit::transform({load<float>(record + kJointBShift), 0.0f, 0.0f, 1.0f}));
        store_translation(record + kJointBTranslation);
        rotate_by_joint_angles(record + kJointBAngles);
        store_basis(record + kJointBBasis);
        call_game(kMatrixPop, 1);

        if (flags() & kOptional) {
            call_game(kMatrixPush, 0);
            call_game(kOptionalPart, record);
            if ((flags() & kOptionalPlaced) == kOptionalPlaced) {
                const uint32_t p = record + kOptionalPosition;
                vector_unit::set_column(3, vector_unit::transform({load<float>(p), 0.0f, load<float>(p + 8), 1.0f}));
                vector_unit::store_matrix(record + kOptionalMatrixCopy);
            }
            call_game(kMatrixPop, 1);
        }
        if (flags() & kArmA) {
            call_game(kMatrixPush, 0);
            call_game(kSolveArm, record, 3);
            call_game(kMatrixPop, 1);
        }
        if (flags() & kArmB) {
            call_game(kMatrixPush, 0);
            call_game(kSolveArm, record, 4);
            call_game(kMatrixPop, 1);
        }
        call_game(kMatrixPop, 1);
    }
    if (flags() & kLowerParts) {
        vector_unit::load_identity();
        call_game(kLowerPoints, record);
        call_game(kLowerMatrix, record);
        store_translation(record + kLowerTranslation);
        call_game(kLowerBasis, record);
        if (flags() & kLegA) {
            call_game(kMatrixPush, 0);
            call_game(kSolveLeg, record, 5);
            call_game(kMatrixPop, 1);
        }
        if (flags() & kLegB) {
            call_game(kMatrixPush, 0);
            call_game(kSolveLeg, record, 6);
            call_game(kMatrixPop, 1);
        }
    }
    call_game(kMatrixPop, 1);
}

namespace {

// The two-segment limbs (arms and legs) of a player model. Each limb has three bone matrices in the record (upper
// segment, lower segment, end) plus one more for its tip, a row of segment offsets in the record (float triples
// from +3492) and the same row in the skeleton's rest table at 0C135210, whose x components the solve uses as the
// segment lengths, a target point (triples from +680) and joint angles (u16 triples from +764).
constexpr uint32_t kAimAtPoint = 0x0C0A9E8A;        // mtx_aim_at_point(point, out distance)
constexpr uint32_t kLoadHeadingEuler = 0x0C0A9F88;  // gfx_mtx_load_heading_euler(record, angles)
constexpr uint32_t kBoneMatrices = 1920, kBoneMatrixBytes = 64;
constexpr uint32_t kBoneTranslation = 48;           // the translation column inside a bone matrix
constexpr uint32_t kSegmentOffsets = 3492;          // float triples in the record
constexpr uint32_t kRestOffsets = 0x0C135210;       // float triples, same rows
constexpr uint32_t kTripleBytes = 12;
constexpr uint32_t kPartFlags = 32;                 // record word: which parts are drawn
constexpr uint32_t kLimbFrameBytes = 124;           // r8-r13, fr12-fr15, pr and 80 bytes of locals

uint32_t bone_matrix(uint32_t record, uint32_t bone) { return record + kBoneMatrices + kBoneMatrixBytes * bone; }

// XMTRX's translation (column 3, first three elements) from three floats at `source` (bit copies).
void load_translation(uint32_t source) {
    for (int r = 0; r < 3; ++r) g_cpu.xf.u[12 + r] = load<uint32_t>(source + 4 * r);
}

struct Bend {
    float cos, sin;
};

// A cosine from the law of cosines clamped to [-1, 1], and the matching non-negative sine (0 once 1 - cos^2 drops
// below 1e-7).
Bend clamped_bend(float cosine) {
    constexpr float kNoSine = 0x1.ad7f28p-24f;   // 1e-7 as the game stores it
    if (cosine > 1.0f) cosine = 1.0f;
    else if (-1.0f > cosine) cosine = -1.0f;
    const float squared = cosine * cosine;
    return {cosine, kNoSine > -squared + 1.0f ? 0.0f : std::sqrt(1.0f - squared)};
}

// The solve itself. XMTRX sits at the limb's root aimed at the target (x along the limb), `distance` is the
// target's distance, `lowerStart` the triple whose x is where the lower segment starts. Out of reach (the two
// lengths not longer than the distance) the limb is straight: the upper bone gets XMTRX's basis and the lower bone
// the whole matrix moved to its start. Otherwise the law of cosines gives the turns about z at the root and at the
// joint, `elbow` choosing the bending direction (an arm's elbow bends the other way from a leg's knee); the upper
// bone gets the first basis, the lower bone its start and the second basis.
void solve_two_segments(float distance, uint32_t upper, uint32_t lower, uint32_t lowerStart, float upperLength,
                        float lowerLength, bool elbow) {
    if (!(upperLength + lowerLength > distance)) {
        store_basis(upper);
        vector_unit::translate(load<float>(lowerStart), 0.0f, 0.0f);
        vector_unit::store_matrix(lower);
        return;
    }
    const float upperSquared = upperLength * upperLength, lowerSquared = lowerLength * lowerLength;
    const Bend root =
        clamped_bend(((lowerSquared - upperSquared) - distance * distance) / ((distance * upperLength) * 2.0f));
    vector_unit::rotate_z(elbow ? -root.sin : root.sin, -root.cos);
    store_basis(upper);
    vector_unit::translate(load<float>(lowerStart), 0.0f, 0.0f);
    store_translation(lower + kBoneTranslation);
    const Bend joint =
        clamped_bend(((upperSquared + lowerSquared) - distance * distance) / ((upperLength * lowerLength) * 2.0f));
    vector_unit::rotate_z(elbow ? joint.sin : -joint.sin, -joint.cos);
    store_basis(lower);
}

}  // namespace

// Places one leg by its target point: kind 5 is the first leg (bones 9-11 and toe 20), any other kind the second
// (bones 12-14 and toe 21); the foot and toe steps run only for kinds 5 and 6 with their part bits set. The hip's
// position (the record's first segment offset, at height 0) is kept in the upper bone; from the rest offset and the
// hip angles XMTRX is aimed at the target and the two segments are solved. The foot takes the third segment offset
// and gfx_mtx_load_heading_euler's orientation by the foot angles. The toe is moved by the fourth offset (y, z) and,
// when its tip (0.09 ahead along -z) is below the ground, pitched up about x by a four-step binary search
// (6144 +- 3072, 1536, 768, 384, stopping when the tip height is exactly 0).
void model_solve_leg(uint32_t record, int32_t kind) {
    vector_unit::require_single_moves("model_solve_leg entered with FPSCR.SZ=1");
    struct Leg {
        uint32_t upperBone, lowerBone, footBone, toeBone;
        uint32_t segments;      // first of the leg's four segment triples
        uint32_t target, angles;   // record offsets; the foot angles follow the hip angles
        uint32_t footParts, toeParts;
    };
    constexpr Leg kLegs[] = {{9, 10, 11, 20, 14, 740, 824, 0x6000, 0x2000},
                             {12, 13, 14, 21, 18, 752, 836, 0x0600, 0x0200}};
    constexpr int32_t kFirstLeg = 5, kSecondLeg = 6;
    constexpr uint32_t kFootAngles = 6;
    constexpr float kToeTip = -0x1.70a3d6p-4f;   // -0.09 as the game stores it
    constexpr uint32_t kSearchStart = 6144, kSearchStep = 3072;
    constexpr int kSearchSteps = 4;

    const uint32_t parts = load<uint32_t>(record + kPartFlags);
    const Leg& leg = kLegs[kind == kFirstLeg ? 0 : 1];
    const bool known = kind == kFirstLeg || kind == kSecondLeg;
    const uint32_t segments = record + kSegmentOffsets + kTripleBytes * leg.segments;
    const uint32_t rest = kRestOffsets + kTripleBytes * leg.segments;
    const uint32_t upper = bone_matrix(record, leg.upperBone), lower = bone_matrix(record, leg.lowerBone);
    GuestFrame frame(kLimbFrameBytes);
    const uint32_t distance = frame[0];

    call_game(kMatrixPush, 0);
    vector_unit::translate(load<float>(segments), 0.0f, load<float>(segments + 8));
    store_translation(upper + kBoneTranslation);
    call_game(kMatrixPop, 1);
    vector_unit::translate(load<float>(rest), 0.0f, load<float>(rest + 8));
    rotate_by_joint_angles(record + leg.angles);
    call_game(kAimAtPoint, record + leg.target, distance);
    const float lowerLength = load<float>(rest + 2 * kTripleBytes);
    const float upperLength = load<float>(rest + kTripleBytes);
    load_translation(upper + kBoneTranslation);
    solve_two_segments(load<float>(distance), upper, lower, segments + kTripleBytes, upperLength, lowerLength, false);

    if (known && (parts & leg.footParts) != 0) {
        vector_unit::translate(load<float>(segments + 2 * kTripleBytes), 0.0f, 0.0f);
        call_game(kLoadHeadingEuler, record, record + leg.angles + kFootAngles);
        vector_unit::store_matrix(bone_matrix(record, leg.footBone));
    }
    if (known && (parts & leg.toeParts) != 0) {
        const uint32_t toe = segments + 3 * kTripleBytes;
        vector_unit::translate(0.0f, load<float>(toe + 4), load<float>(toe + 8));
        // Height of the toe tip with the toe pitched by `pitch` (none for the first probe), under a pushed matrix.
        const auto tip_height = [](const uint32_t* pitch) {
            call_game(kMatrixPush, 0);
            if (pitch != nullptr) rotate_x(*pitch);
            vector_unit::translate(0.0f, 0.0f, kToeTip);
            const float height = vector_unit::column(3).y;
            call_game(kMatrixPop, 1);
            return height;
        };
        if (0.0f > tip_height(nullptr)) {
            uint32_t pitch = kSearchStart, step = kSearchStep;
            for (int i = 0; i < kSearchSteps; ++i) {
                const float height = tip_height(&pitch);
                if (0.0f > height) pitch += step;
                else if (height > 0.0f) pitch -= step;
                else break;
                step >>= 1;
            }
            rotate_x(pitch);
        }
        vector_unit::store_matrix(bone_matrix(record, leg.toeBone));
    }
}

// Places one arm by its target point: kind 3 is the first arm (bones 2-4 and 18), any other kind the second (bones
// 5-7 and 19); the hand and tip steps run only for kinds 3 and 4 with their part bits set. The shoulder is the
// first segment offset (at height 0); from the rest offset and the shoulder angles, the upper bone's start is that
// point moved by the second segment offset's z, and from the second rest offset and the next angles XMTRX is
// aimed at the target and the two segments are solved, at the upper bone's start. The hand takes the fourth
// segment offset's x and the third angles, the tip the fifth offset's x.
void model_solve_arm(uint32_t record, int32_t kind) {
    vector_unit::require_single_moves("model_solve_arm entered with FPSCR.SZ=1");
    struct Arm {
        uint32_t upperBone, lowerBone, handBone, tipBone;
        uint32_t segments;      // first of the arm's five segment triples (the rest table has four)
        uint32_t target, angles;   // record offsets; three angle triples
        uint32_t handParts, tipParts;
    };
    constexpr Arm kArms[] = {{2, 3, 4, 18, 3, 716, 782, 0x01800000, 0x00800000},
                             {5, 6, 7, 19, 8, 728, 800, 0x000C0000, 0x00040000}};
    constexpr int32_t kFirstArm = 3, kSecondArm = 4;
    constexpr uint32_t kAngleTriple = 6;

    const uint32_t parts = load<uint32_t>(record + kPartFlags);
    const Arm& arm = kArms[kind == kFirstArm ? 0 : 1];
    const bool known = kind == kFirstArm || kind == kSecondArm;
    const uint32_t segments = record + kSegmentOffsets + kTripleBytes * arm.segments;
    const uint32_t rest = kRestOffsets + kTripleBytes * arm.segments;
    const uint32_t angles = record + arm.angles;
    const uint32_t upper = bone_matrix(record, arm.upperBone), lower = bone_matrix(record, arm.lowerBone);
    GuestFrame frame(kLimbFrameBytes);
    const uint32_t distance = frame[0];

    call_game(kMatrixPush, 0);
    vector_unit::translate(load<float>(segments), 0.0f, load<float>(segments + 8));
    uint32_t shoulder[3];   // the translation, kept in the original's locals
    for (int r = 0; r < 3; ++r) shoulder[r] = g_cpu.xf.u[12 + r];
    call_game(kMatrixPop, 1);
    vector_unit::translate(load<float>(rest), 0.0f, load<float>(rest + 8));
    rotate_by_joint_angles(angles);
    call_game(kMatrixPush, 0);
    for (int r = 0; r < 3; ++r) g_cpu.xf.u[12 + r] = shoulder[r];
    vector_unit::translate(0.0f, 0.0f, load<float>(segments + kTripleBytes + 8));
    store_translation(upper + kBoneTranslation);
    call_game(kMatrixPop, 1);
    vector_unit::translate(0.0f, 0.0f, load<float>(rest + kTripleBytes + 8));
    rotate_by_joint_angles(angles + kAngleTriple);
    call_game(kAimAtPoint, record + arm.target, distance);
    const float lowerLength = load<float>(rest + 3 * kTripleBytes);
    const float upperLength = load<float>(rest + 2 * kTripleBytes);
    load_translation(upper + kBoneTranslation);
    solve_two_segments(load<float>(distance), upper, lower, segments + 2 * kTripleBytes, upperLength, lowerLength,
                       true);

    if (known && (parts & arm.handParts) != 0) {
        vector_unit::translate(load<float>(segments + 3 * kTripleBytes), 0.0f, 0.0f);
        rotate_by_joint_angles(angles + 2 * kAngleTriple);
        vector_unit::store_matrix(bone_matrix(record, arm.handBone));
    }
    if (known && (parts & arm.tipParts) != 0) {
        vector_unit::translate(load<float>(segments + 4 * kTripleBytes), 0.0f, 0.0f);
        vector_unit::store_matrix(bone_matrix(record, arm.tipBone));
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0AAE9C, model_part_mtx_heading_pitch, game::gfx::model_part_mtx_heading_pitch)
VS2_GAME_FUNCTION(0x0C0AAFBC, model_part_mtx_heading, game::gfx::model_part_mtx_heading)
VS2_GAME_FUNCTION(0x0C0AADB2, model_part_points_to_view, game::gfx::model_part_points_to_view)
VS2_GAME_FUNCTION(0x0C0A91C4, model_rotate_part_store_basis, game::gfx::model_rotate_part_store_basis)
VS2_GAME_FUNCTION(0x0C0AA052, model_draw_parts_by_flags, game::gfx::model_draw_parts_by_flags)
VS2_GAME_FUNCTION(0x0C0AA9DC, model_place_points_look_at, game::gfx::model_place_points_look_at)
VS2_GAME_FUNCTION(0x0C0A92A8, model_solve_leg, game::gfx::model_solve_leg)
VS2_GAME_FUNCTION(0x0C0A987E, model_solve_arm, game::gfx::model_solve_arm)
