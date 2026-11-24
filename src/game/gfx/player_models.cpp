// Drawing pieces of the player models: sets of models attached to the bones of a player's skeleton (bone
// matrices from +1920 of the player record, 64 bytes each) and the ground shadow.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

using math::fsca_sin_cos;
using math::SineCosine;

constexpr uint32_t kMultiplyByMatrix = 0x0C0293C0;   // math_mtx_postmultiply(m): XMTRX = XMTRX * m
constexpr uint32_t kModelDrawIndex = 0x0C11452E;
constexpr uint32_t kBoneMatrices = 1920;             // offset of the bone matrices in the player record
constexpr uint32_t kBoneMatrixBytes = 64;

// For each of the first `count` entries of the bone table (s16 bone numbers at 0C17BD20) and the model table
// (s16 model indices at 0C17BD34): makes `view` the current matrix, multiplies in that bone's matrix and draws
// the model.
void draw_bone_models(uint32_t player, uint32_t view, uint32_t count) {
    constexpr uint32_t kBoneTable = 0x0C17BD20, kModelTable = 0x0C17BD34;
    GuestFrame frame(36);   // r8-r13, pr and two saved arguments
    for (uint32_t offset = 0; offset < 2 * count; offset += 2) {
        vector_unit::load_matrix(view);
        const int32_t bone = load<int16_t>(kBoneTable + offset);
        call_game(kMultiplyByMatrix, player + kBoneMatrices + (static_cast<uint32_t>(bone) << 6));
        call_game(kModelDrawIndex, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kModelTable + offset))));
    }
}

// Library and model-drawing routines used by the player refresh.
constexpr uint32_t kModelDrawIndexUnit = 0x0C1145A6, kModelDrawIndexLerp = 0x0C1145A8;
constexpr uint32_t kSetContext1 = 0x0C02B420;        // gfx_set_ctx_1(value)
constexpr uint32_t kMatrixTranslate = 0x0C029F60;    // gfx_mtx_translate(vec3)
constexpr uint32_t kDrawMarker = 0x0C0DD01C;  // model_draw_player_shadow(player, light, x, z): the detail drawn, < 0: none
constexpr uint32_t kDrawMarkerSlot = 0x0C0DD5A8;  // 0C0DD5A8(player, kind, slot, x, z)

// Offsets in the player record.
constexpr uint32_t kTeamIndex = 12;  // s8
constexpr uint32_t kMarkerKind = 13;  // s8
constexpr uint32_t kSetIndex = 17;  // s8
constexpr uint32_t kModelSet = 20;  // s8: selects the row of 38 part models
constexpr uint32_t kFlags = 28;  // word; 0x2000: drawn in this pass
constexpr uint32_t kGroundX = 1136, kGroundZ = 1144;
constexpr uint32_t kScaled = 1244;  // word: non-zero when the parts have their own scale
constexpr uint32_t kPartScales = 1248;  // three floats per part
constexpr uint32_t kPartContext = 1512;  // one float per part, for gfx_set_ctx_1
constexpr uint32_t kPartModels = 3332;  // s16 model indices, 38 per model set, -1: none
constexpr uint32_t kOwner = 3328;  // word: record whose word +200 is the marker mode

// The model of a part, drawn reduced (fraction 0.3) in one particular situation of the match - context +52's
// halfwords +4 == 3 and +16 == 11, the match record (context +8) word +112 == 3 with the player not in the team at
// its word +124, and byte +208 of context +28's record == 1 - and at full size otherwise.
void draw_part_model(uint32_t player, uint32_t context, int16_t model) {
    constexpr float kReducedFraction = 0x1.333332p-2f;  // 0.3 as the game stores it
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(model));
    const uint32_t state = load<uint32_t>(context + 52);
    const bool reduced = load<int16_t>(state + 4) == 3 && load<int32_t>(load<uint32_t>(context + 8) + 112) == 3 &&
                         load<int8_t>(player + kTeamIndex) != load<int32_t>(load<uint32_t>(context + 8) + 124) &&
                         load<uint8_t>(load<uint32_t>(context + 28) + 208) == 1 && load<int16_t>(state + 16) == 11;
    if (reduced)
        call_game(kModelDrawIndexLerp, index, kReducedFraction);
    else
        call_game(kModelDrawIndexUnit, index);
}

// When the player's parts are scaled, scales the current matrix by the part's triple and passes its context value.
void apply_part_scale(uint32_t player, uint32_t part) {
    if (load<uint32_t>(player + kScaled) == 0) return;
    const uint32_t scale = player + kPartScales + 12 * part;
    vector_unit::scale_columns(load<float>(scale), load<float>(scale + 4), load<float>(scale + 8));
    call_game(kSetContext1, load<float>(player + kPartContext + 4 * part));
}

}  // namespace

// The deferred refresh of a player in the ordered drawing pass (the player's flag 0x2000 set): draws the 16 part
// models of its model set on the skeleton's bone matrices, then three more parts (models 16..18 of the set) on
// the bones listed at 0C17B838, each translated by an offset from the table at 0C17B840 (or 0C17B9F0 for marker
// kind 0) chosen by the set indices +17 and +20; then the shadows under the player (0C0DD01C /
// 0C0DD5A8, kinds 0..3, by the flags at 0C285C2C, 0C285C2B and 0C2E48F8).
void model_draw_players_full_set(uint32_t player, ContextPointer context) {
    vector_unit::require_single_moves("model_draw_players_full_set entered with FPSCR.SZ=1");
    constexpr uint32_t kDrawnThisPass = 0x2000;
    constexpr int32_t kModelsPerSet = 38;
    constexpr uint32_t kBodyParts = 16, kExtraPartsEnd = 19;
    constexpr uint32_t kExtraBones = 0x0C17B838;  // s16 bone numbers of the extra parts
    constexpr uint32_t kOffsets = 0x0C17B840, kOffsetsKind0 = 0x0C17B9F0;
    constexpr uint32_t kOffsetPartBytes = 144, kOffsetSetBytes = 48, kOffsetRowBytes = 12;
    constexpr uint32_t kMarkersEnabled = 0x0C285C2C, kSlotMarkersEnabled = 0x0C285C2B;  // s8 flags
    constexpr uint32_t kMarkerPass = 0x0C2E48F8;  // s8 flag
    constexpr int32_t kMarkerModeA = 4, kMarkerModeB = 1;
    constexpr int8_t kNoSlotMarkerKind = 5;
    constexpr int32_t kMarkerKinds = 4;
    const uint32_t ctx = context.address;

    // Each exit ends in a tail call of a marker routine with these arguments, or in a plain return.
    enum class Tail { None, Marker, MarkerSlot } tail = Tail::None;
    int32_t tailKind = 0, tailSlot = 0;
    {
        SavedMacl savedMacl;  // the original saves MACL; the setters it calls change it
        GuestFrame frame(64);  // r8-r13, fr15, pr, macl and 28 bytes of locals
        if ((load<uint32_t>(player + kFlags) & kDrawnThisPass) == 0) return;
        const int32_t modelSet = load<int8_t>(player + kModelSet);
        const uint32_t models = player + kPartModels + static_cast<uint32_t>(kModelsPerSet * modelSet);

        for (uint32_t part = 0; part < kBodyParts; ++part) {
            const int16_t model = load<int16_t>(models + 2 * part);
            if (model == -1) continue;
            vector_unit::load_matrix(player + kBoneMatrices + kBoneMatrixBytes * part);
            apply_part_scale(player, part);
            draw_part_model(player, ctx, model);
        }
        for (uint32_t part = kBodyParts, extra = 0; part < kExtraPartsEnd; ++part, ++extra) {
            const int16_t model = load<int16_t>(models + 2 * part);
            if (model == -1) continue;
            const uint32_t bone = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kExtraBones + 2 * extra)));
            vector_unit::load_matrix(player + kBoneMatrices + (bone << 6));
            apply_part_scale(player, bone);
            const uint32_t table = load<int8_t>(player + kMarkerKind) == 0 ? kOffsetsKind0 : kOffsets;
            const int32_t set = load<int8_t>(player + kSetIndex);
            const uint32_t offset = table + kOffsetPartBytes * extra + static_cast<uint32_t>(kOffsetSetBytes * set) +
                                    static_cast<uint32_t>(kOffsetRowBytes * modelSet);
            call_game(kMatrixTranslate, offset);
            draw_part_model(player, ctx, model);
        }

        auto marker = [&](int32_t kind) {
            return call_game<int32_t>(kDrawMarker, player, kind, load<float>(player + kGroundX),
                                      load<float>(player + kGroundZ));
        };
        if (load<int8_t>(kMarkersEnabled) != 0) {
            const int32_t mode = load<int32_t>(load<uint32_t>(player + kOwner) + 200);
            if (mode != kMarkerModeA && mode != kMarkerModeB) return;
            if (load<int8_t>(kMarkerPass) != 0) {
                marker(2);
                tailKind = 3;
            }
            tail = Tail::Marker;
        } else if (load<int8_t>(kSlotMarkersEnabled) != 0 && load<int8_t>(kMarkerPass) != 0 &&
                   load<int8_t>(player + kMarkerKind) != 0 && load<int8_t>(player + kMarkerKind) != kNoSlotMarkerKind) {
            const int32_t slot = marker(0);
            if (static_cast<int8_t>(slot) < 0) return;
            tail = Tail::MarkerSlot, tailKind = 1, tailSlot = slot;
        } else if (load<int8_t>(kMarkerPass) == 0) {
            tail = Tail::Marker;
        } else {
            for (int32_t kind = 0; kind < kMarkerKinds; ++kind) {
                const int32_t slot = marker(kind);
                if (static_cast<int8_t>(slot) < 0) continue;
                for (; kind < kMarkerKinds; ++kind)
                    call_game(kDrawMarkerSlot, player, kind, slot, load<float>(player + kGroundX),
                              load<float>(player + kGroundZ));
                return;
            }
            return;
        }
    }
    // The original pops its frame (restoring MACL) and branches to the marker routine.
    const float x = load<float>(player + kGroundX), z = load<float>(player + kGroundZ);
    if (tail == Tail::Marker)
        tail_call_game(kDrawMarker, player, tailKind, x, z);
    else
        tail_call_game(kDrawMarkerSlot, player, tailKind, tailSlot, x, z);
}

// The other form of the deferred refresh, used by match_players_frame_update for a player whose hide requests
// (+3772 / +3773) are set: the same flag test, part scaling and reduced-draw rule as model_draw_players_full_set, but
//  - the part models are always the first row at +3332 (no model-set row), and parts 11 and 14 are left out of the
//    16 body parts;
//  - the offsets of parts 16..18 are chosen by the set index +17 only (no model-set row either);
//  - four more models follow, at full size and unscaled, on bones 11, 14, 20 and 21: a pair from the table at
//    0C1932D8 and a pair from 0C1934A0 (0C193668 / 0C193830 when context +52's halfword +8 is non-zero, the player's
//    side +14 is 1 and the alternate flag 0C1A0918 is set). Both tables have three 4-byte pairs per pose (+16); the
//    pair is picked by the top two bits of the halfword +2 of the pose's 14-byte row number +13 at 0C1651BC;
//  - the markers: with 0C285C2C set, kind 0 alone when the marker pass flag 0C2E48F8 is clear, else kinds 0 then 2
//    for a player left of the centre line (x < 0) and 1 then 3 otherwise; with 0C285C2B set (and the usual
//    conditions), kind 2 and, when it gives a slot, the slot marker of kind 3; else kind 0 or the four-kind scan of
//    model_draw_players_full_set.
void model_draw_players_deferred_refresh(uint32_t player, ContextPointer context) {
    vector_unit::require_single_moves("model_draw_players_deferred_refresh entered with FPSCR.SZ=1");
    constexpr uint32_t kDrawnThisPass = 0x2000;
    constexpr uint32_t kBodyParts = 16, kExtraPartsEnd = 19;
    constexpr uint32_t kLeftOutA = 11, kLeftOutB = 14;  // body parts drawn from the pose tables instead
    constexpr uint32_t kExtraBones = 0x0C17B838;  // s16 bone numbers of the extra parts
    constexpr uint32_t kOffsets = 0x0C17B840, kOffsetsKind0 = 0x0C17B9F0;
    constexpr uint32_t kOffsetPartBytes = 144, kOffsetSetBytes = 48;
    constexpr uint32_t kPose = 16, kSide = 14;  // s8
    constexpr uint32_t kPoseRows = 0x0C1651BC;  // word per pose: base of its 14-byte rows
    constexpr int16_t kPoseRowBytes = 14;
    constexpr uint32_t kPairSelector = 2;  // halfword of the row; its top two bits pick the pair
    constexpr uint32_t kPairSelectorBits = 2;  // bitfield (offset 0, width 2) for bitfield_extract_s16
    constexpr uint32_t kPairTableA = 0x0C1932D8, kPairTableB = 0x0C1934A0;  // s16 model pairs
    constexpr uint32_t kPairTableAltA = 0x0C193668, kPairTableAltB = 0x0C193830;
    constexpr uint32_t kPairsPerPose = 3, kPairBytes = 4;
    constexpr uint32_t kAlternateFlag = 0x0C1A0918;
    constexpr int8_t kAlternateSide = 1;
    constexpr uint32_t kTableBoneA1 = 11, kTableBoneA2 = 14, kTableBoneB1 = 20, kTableBoneB2 = 21;
    constexpr uint32_t kMarkersEnabled = 0x0C285C2C, kSlotMarkersEnabled = 0x0C285C2B;  // s8 flags
    constexpr uint32_t kMarkerPass = 0x0C2E48F8;  // s8 flag
    constexpr int8_t kNoSlotMarkerKind = 5;
    constexpr int32_t kMarkerKinds = 4;
    const uint32_t ctx = context.address;
    const auto bone_matrix = [&](uint32_t bone) { return player + kBoneMatrices + kBoneMatrixBytes * bone; };
    const auto model_index = [](uint32_t address) {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
    };

    enum class Tail { None, Marker, MarkerSlot } tail = Tail::None;
    int32_t tailKind = 0, tailSlot = 0;
    {
        SavedMacl savedMacl;  // the original saves MACL; it multiplies, and so do the setters it calls
        GuestFrame frame(56);  // r8-r13, fr15, pr, macl and 20 bytes of locals
        if ((load<uint32_t>(player + kFlags) & kDrawnThisPass) == 0) return;
        const uint32_t models = player + kPartModels;

        for (uint32_t part = 0; part < kBodyParts; ++part) {
            const int16_t model = load<int16_t>(models + 2 * part);
            if (model == -1 || part == kLeftOutA || part == kLeftOutB) continue;
            vector_unit::load_matrix(bone_matrix(part));
            apply_part_scale(player, part);
            draw_part_model(player, ctx, model);
        }
        for (uint32_t part = kBodyParts, extra = 0; part < kExtraPartsEnd; ++part, ++extra) {
            const int16_t model = load<int16_t>(models + 2 * part);
            if (model == -1) continue;
            const uint32_t bone = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kExtraBones + 2 * extra)));
            vector_unit::load_matrix(player + kBoneMatrices + (bone << 6));
            apply_part_scale(player, bone);
            const uint32_t table = load<int8_t>(player + kMarkerKind) == 0 ? kOffsetsKind0 : kOffsets;
            const int32_t set = load<int8_t>(player + kSetIndex);
            const uint32_t offset = table + kOffsetPartBytes * extra + static_cast<uint32_t>(kOffsetSetBytes * set);
            call_game(kMatrixTranslate, offset);
            draw_part_model(player, ctx, model);
        }

        const int32_t pose = load<int8_t>(player + kPose);
        const uint32_t rows = load<uint32_t>(kPoseRows + 4 * static_cast<uint32_t>(pose));
        const int32_t rowOffset = multiply_s16(kPoseRowBytes, load<int8_t>(player + kMarkerKind));
        const uint32_t pair =
            bitfield_extract_s16(rows + static_cast<uint32_t>(rowOffset) + kPairSelector, kPairSelectorBits);
        const uint32_t entry = kPairBytes * (pair + kPairsPerPose * static_cast<uint32_t>(pose));
        const bool alternate = load<int16_t>(load<uint32_t>(ctx + 52) + 8) != 0 &&
                               load<int8_t>(player + kSide) == kAlternateSide && load<uint32_t>(kAlternateFlag) != 0;
        const uint32_t pairA = (alternate ? kPairTableAltA : kPairTableA) + entry;
        const uint32_t pairB = (alternate ? kPairTableAltB : kPairTableB) + entry;
        const struct {
            uint32_t bone, model;
        } tableModels[] = {
            {kTableBoneA1, pairA}, {kTableBoneA2, pairA + 2}, {kTableBoneB1, pairB}, {kTableBoneB2, pairB + 2}};
        for (const auto& drawn : tableModels) {
            vector_unit::load_matrix(bone_matrix(drawn.bone));
            call_game(kModelDrawIndexUnit, model_index(drawn.model));
        }

        auto marker = [&](int32_t kind) {
            return call_game<int32_t>(kDrawMarker, player, kind, load<float>(player + kGroundX),
                                      load<float>(player + kGroundZ));
        };
        if (load<int8_t>(kMarkersEnabled) != 0) {
            tail = Tail::Marker;
            if (load<int8_t>(kMarkerPass) == 0) {
                tailKind = 0;
            } else if (0.0f > load<float>(player + kGroundX)) {
                marker(0);
                tailKind = 2;
            } else {
                marker(1);
                tailKind = 3;
            }
        } else if (load<int8_t>(kSlotMarkersEnabled) != 0 && load<int8_t>(kMarkerPass) != 0 &&
                   load<int8_t>(player + kMarkerKind) != 0 && load<int8_t>(player + kMarkerKind) != kNoSlotMarkerKind) {
            const int32_t slot = marker(2);
            if (static_cast<int8_t>(slot) < 0) return;
            tail = Tail::MarkerSlot, tailKind = 3, tailSlot = slot;
        } else if (load<int8_t>(kMarkerPass) == 0) {
            tail = Tail::Marker;
        } else {
            for (int32_t kind = 0; kind < kMarkerKinds; ++kind) {
                const int32_t slot = marker(kind);
                if (static_cast<int8_t>(slot) < 0) continue;
                for (; kind < kMarkerKinds; ++kind)
                    call_game(kDrawMarkerSlot, player, kind, slot, load<float>(player + kGroundX),
                              load<float>(player + kGroundZ));
                return;
            }
            return;
        }
    }
    // The original pops its frame (restoring MACL) and branches to the marker routine.
    const float x = load<float>(player + kGroundX), z = load<float>(player + kGroundZ);
    if (tail == Tail::Marker)
        tail_call_game(kDrawMarker, player, tailKind, x, z);
    else
        tail_call_game(kDrawMarkerSlot, player, tailKind, tailSlot, x, z);
}

// The six- and ten-model sets of a player (`player`), drawn under the matrix at `view`.
void model_draw_indexed_set6(uint32_t player, uint32_t /*unused*/, uint32_t view) {
    vector_unit::require_single_moves("model_draw_indexed_set6 entered with FPSCR.SZ=1");
    draw_bone_models(player, view, 6);
}
void model_draw_indexed_set10(uint32_t player, uint32_t /*unused*/, uint32_t view) {
    vector_unit::require_single_moves("model_draw_indexed_set10 entered with FPSCR.SZ=1");
    draw_bone_models(player, view, 10);
}

// Draws a player's ground shadow (model 28858) under `orientation` (16 floats): the matrix starts as a
// translation to the player's ground position (x +1136, z +1144) lifted by 0.04 - 0.005 * `layer` (so shadows
// drawn later lie a little lower), is multiplied by the orientation and turned half round when its element [6]
// is positive; then it is stretched along X by 1.15 / |sin a| (capped at 4 below |sin a| = 0.28), where a is a
// quarter turn minus the angle at 0C2E4946, and the stretch divided by the sine of a quarter turn minus the angle
// at 0C2E4944 goes to gfx_set_ctx_1.
void model_draw_ground_shadow(uint32_t player, int32_t layer, uint32_t orientation) {
    vector_unit::require_single_moves("model_draw_ground_shadow entered with FPSCR.SZ=1");
    constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
    constexpr float kLift = 0.04f, kLayerStep = 0.005f;
    constexpr uint32_t kOrientationFlip = 24;  // float [6] of the orientation
    constexpr uint32_t kHalfTurn = 32768;
    constexpr int32_t kQuarterTurn = 16384;
    constexpr uint32_t kStretchAngle = 0x0C2E4946, kSetAngle = 0x0C2E4944;  // u16 binary angles
    constexpr float kStretchLimit = 0x1.1eb85p-2f;  // 0.28 as the game stores it
    constexpr float kStretch = 1.15f, kMaxStretch = 4.0f;
    constexpr uint32_t kSetContext1 = 0x0C02B420;  // gfx_set_ctx_1(value)
    constexpr uint32_t kShadowModel = 28858;
    GuestFrame frame(40);  // fr14, fr15, pr and 28 bytes of locals

    vector_unit::load_identity();
    const float height = kLift - static_cast<float>(layer) * kLayerStep;
    vector_unit::set_column(
        3, vector_unit::transform({load<float>(player + kPositionX), height, load<float>(player + kPositionZ), 1.0f}));
    call_game(kMultiplyByMatrix, orientation);
    if (load<float>(orientation + kOrientationFlip) > 0.0f) {
        const SineCosine half = fsca_sin_cos(kHalfTurn);
        vector_unit::rotate_y(half.sin, half.cos);
    }
    const SineCosine stretchAngle =
        fsca_sin_cos(static_cast<uint32_t>(kQuarterTurn - static_cast<int32_t>(load<uint16_t>(kStretchAngle))));
    const float sine = std::fabs(stretchAngle.sin);
    const float stretch = sine > kStretchLimit ? kStretch / sine : kMaxStretch;
    vector_unit::scale_columns(stretch, 1.0f, 1.0f);
    const SineCosine setAngle =
        fsca_sin_cos(static_cast<uint32_t>(kQuarterTurn - static_cast<int32_t>(load<uint16_t>(kSetAngle))));
    call_game(kSetContext1, stretch / setAngle.sin);
    call_game(kModelDrawIndex, kShadowModel);
}

// model_draw_player_unit_ctx @0C0DC934 (player, scale): the extra model drawn on a player (flag 0x2000, model set 0..2):
// the second bone matrix becomes the current matrix, its origin moved by the player's second part scale's z times
// 0.1 along the matrix's z axis, and its axes scaled by `scale` times that part's three scale factors; the part's
// context value (+1516) goes to gfx_set_ctx_1 and the model 3676 (3678 when the player's byte +19 is above 1) is
// drawn (a tail call, after the caller's fr12..fr15 and the frame are restored). The scale triple is parked in the
// frame as the original does; FPUL ends holding the matrix's last word.
void model_draw_player_unit_ctx(uint32_t player, float scale) {
    vector_unit::require_single_moves("model_draw_player_unit_ctx entered with FPSCR.SZ=1");
    constexpr uint32_t kDrawnThisPass = 0x2000;
    constexpr int8_t kLastModelSet = 2;
    constexpr uint32_t kSecondBone = 1;
    constexpr uint32_t kPartScalesSecond = kPartScales + 12;     // the second part's scale triple
    constexpr uint32_t kSizeByte = 19;
    constexpr int8_t kLargeSize = 1;
    constexpr uint32_t kModelSmall = 3676, kModelLarge = 3678;
    constexpr float kLift = 0x1.999998p-4f;   // 0.099999994 (0x3DCCCCCC)
    static_assert(__builtin_bit_cast(uint32_t, kLift) == 0x3DCCCCCCu);
    uint32_t model;
    {
        const SavedCalleeSavedFloats calleeSavedFloats;
        GuestFrame frame(40);   // three pushed floats, a local, pr, fr12..fr15 and r13
        if ((load<uint32_t>(player + kFlags) & kDrawnThisPass) == 0) return;
        if (load<int8_t>(player + kModelSet) > kLastModelSet) return;
        vector_unit::load_matrix(player + kBoneMatrices + kBoneMatrixBytes * kSecondBone);
        const uint32_t partScale = player + kPartScalesSecond;
        const float scaleY = load<float>(partScale + 4), scaleX = load<float>(partScale), scaleZ = load<float>(partScale + 8);
        store<float>(frame[12], scaleY);
        const float contextValue = load<float>(player + kPartContext + 4);
        vector_unit::translate(0.0f, 0.0f, scaleZ * kLift);
        const float x = scale * scaleX, z = scale * scaleZ, y = scale * scaleY;
        store<float>(frame[8], z);
        store<float>(frame[4], y);
        store<float>(frame[0], x);
        g_cpu.fpul = g_cpu.xf.u[15];
        vector_unit::scale_columns(x, y, z);
        call_game(kSetContext1, contextValue);
        model = load<int8_t>(player + kSizeByte) > kLargeSize ? kModelLarge : kModelSmall;
    }
    tail_call_game(kModelDrawIndexUnit, model);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0DCF24, model_draw_indexed_set6, game::gfx::model_draw_indexed_set6)
VS2_GAME_FUNCTION(0x0C0DCFA0, model_draw_indexed_set10, game::gfx::model_draw_indexed_set10)
VS2_GAME_FUNCTION(0x0C0DCDC4, model_draw_ground_shadow, game::gfx::model_draw_ground_shadow)
VS2_GAME_FUNCTION(0x0C0DD6AC, model_draw_players_full_set, game::gfx::model_draw_players_full_set)
VS2_GAME_FUNCTION(0x0C0DDACC, model_draw_players_deferred_refresh, game::gfx::model_draw_players_deferred_refresh)
VS2_GAME_FUNCTION(0x0C0DC934, model_draw_player_unit_ctx, game::gfx::model_draw_player_unit_ctx)
