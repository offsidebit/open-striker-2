// Drawing pieces of the player models: sets of models attached to the bones of a player's skeleton (bone
// matrices from +1920 of the player record, 64 bytes each) and the ground shadow.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

using math::fsca_sin_cos;
using math::SineCosine;

constexpr uint32_t kMultiplyByMatrix = 0x0C0293C0;   // math_xform_4vec4_xmtrx(m): XMTRX = XMTRX * m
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
constexpr uint32_t kDrawMarker = 0x0C0DD01C;         // sub_0c0dd01c(player, kind, x, z): returns a s8 slot, < 0: none
constexpr uint32_t kDrawMarkerSlot = 0x0C0DD5A8;     // sub_0c0dd5a8(player, kind, slot, x, z)

// Offsets in the player record.
constexpr uint32_t kTeamIndex = 12;                  // s8
constexpr uint32_t kMarkerKind = 13;                 // s8
constexpr uint32_t kSetIndex = 17;                   // s8
constexpr uint32_t kModelSet = 20;                   // s8: selects the row of 38 part models
constexpr uint32_t kFlags = 28;                      // word; 0x2000: drawn in this pass
constexpr uint32_t kGroundX = 1136, kGroundZ = 1144;
constexpr uint32_t kScaled = 1244;                   // word: non-zero when the parts have their own scale
constexpr uint32_t kPartScales = 1248;               // three floats per part
constexpr uint32_t kPartContext = 1512;              // one float per part, for gfx_set_ctx_1
constexpr uint32_t kPartModels = 3332;               // s16 model indices, 38 per model set, -1: none
constexpr uint32_t kOwner = 3328;                    // word: record whose word +200 is the marker mode

// The model of a part, drawn reduced (fraction 0.3) in one particular situation of the match - context +52's
// halfwords +4 == 3 and +16 == 11, the match record (context +8) word +112 == 3 with the player not in the team at
// its word +124, and byte +208 of context +28's record == 1 - and at full size otherwise.
void draw_part_model(uint32_t player, uint32_t context, int16_t model) {
    constexpr float kReducedFraction = 0x1.333332p-2f;   // 0.3 as the game stores it
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(model));
    const uint32_t state = load<uint32_t>(context + 52);
    const bool reduced = load<int16_t>(state + 4) == 3 && load<int32_t>(load<uint32_t>(context + 8) + 112) == 3 &&
                         load<int8_t>(player + kTeamIndex) != load<int32_t>(load<uint32_t>(context + 8) + 124) &&
                         load<uint8_t>(load<uint32_t>(context + 28) + 208) == 1 && load<int16_t>(state + 16) == 11;
    if (reduced) call_game(kModelDrawIndexLerp, index, kReducedFraction);
    else call_game(kModelDrawIndexUnit, index);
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
// kind 0) chosen by the set indices +17 and +20; then the markers under the player (sub_0c0dd01c /
// sub_0c0dd5a8, kinds 0..3, by the flags at 0C285C2C, 0C285C2B and 0C2E48F8).
void model_draw_players_a(uint32_t player, ContextPointer context) {
    vector_unit::require_single_moves("model_draw_players_a entered with FPSCR.SZ=1");
    constexpr uint32_t kDrawnThisPass = 0x2000;
    constexpr int32_t kModelsPerSet = 38;
    constexpr uint32_t kBodyParts = 16, kExtraPartsEnd = 19;
    constexpr uint32_t kExtraBones = 0x0C17B838;       // s16 bone numbers of the extra parts
    constexpr uint32_t kOffsets = 0x0C17B840, kOffsetsKind0 = 0x0C17B9F0;
    constexpr uint32_t kOffsetPartBytes = 144, kOffsetSetBytes = 48, kOffsetRowBytes = 12;
    constexpr uint32_t kMarkersEnabled = 0x0C285C2C, kSlotMarkersEnabled = 0x0C285C2B;   // s8 flags
    constexpr uint32_t kMarkerPass = 0x0C2E48F8;                                          // s8 flag
    constexpr int32_t kMarkerModeA = 4, kMarkerModeB = 1;
    constexpr int8_t kNoSlotMarkerKind = 5;
    constexpr int32_t kMarkerKinds = 4;
    const uint32_t ctx = context.address;

    // Each exit ends in a tail call of a marker routine with these arguments, or in a plain return.
    enum class Tail { None, Marker, MarkerSlot } tail = Tail::None;
    int32_t tailKind = 0, tailSlot = 0;
    {
        SavedMacl savedMacl;    // the original saves MACL; the setters it calls change it
        GuestFrame frame(64);   // r8-r13, fr15, pr, macl and 28 bytes of locals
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
    if (tail == Tail::Marker) tail_call_game(kDrawMarker, player, tailKind, x, z);
    else tail_call_game(kDrawMarkerSlot, player, tailKind, tailSlot, x, z);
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
    constexpr uint32_t kOrientationFlip = 24;           // float [6] of the orientation
    constexpr uint32_t kHalfTurn = 32768;
    constexpr int32_t kQuarterTurn = 16384;
    constexpr uint32_t kStretchAngle = 0x0C2E4946, kSetAngle = 0x0C2E4944;   // u16 binary angles
    constexpr float kStretchLimit = 0x1.1eb85p-2f;      // 0.28 as the game stores it
    constexpr float kStretch = 1.15f, kMaxStretch = 4.0f;
    constexpr uint32_t kSetContext1 = 0x0C02B420;      // gfx_set_ctx_1(value)
    constexpr uint32_t kShadowModel = 28858;
    GuestFrame frame(40);   // fr14, fr15, pr and 28 bytes of locals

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

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0DCF24, model_draw_indexed_set6, game::gfx::model_draw_indexed_set6)
VS2_GAME_FUNCTION(0x0C0DCFA0, model_draw_indexed_set10, game::gfx::model_draw_indexed_set10)
VS2_GAME_FUNCTION(0x0C0DCDC4, model_draw_ground_shadow, game::gfx::model_draw_ground_shadow)
VS2_GAME_FUNCTION(0x0C0DD6AC, model_draw_players_a, game::gfx::model_draw_players_a)
