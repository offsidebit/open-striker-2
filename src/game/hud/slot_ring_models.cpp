// hud_draw_slot_and_ring_models: in the match mode 3 overlay (phase 2, step at most 8, both option sides set), the
// player markers drawn in front of the camera as tiny models just past the near plane: per player a slot-state
// marker and a ring under it, then the screen frame and the ring around the event-ring's current entry.
//
// Register state: the original keeps its sizes in the callee-saved fr12..fr15 (saved and restored); its callees -
// gfx_mtx_push/pop, model_draw_index_fast / _lerp_fast (XMTRX and their arguments only, the apparent float inputs
// being XMTRX read after a bank swap), gfx_set_ctx_1 (fr4), gfx_flush_dirty_state (gbr, left as the caller set it),
// match_get_slot_state and gd_status_second_word_get - read none of them. XMTRX is built here exactly as the
// original builds it.
#include "abi.h"
#include "guest.h"
#include "hud/matrix_steps.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kMtxPush = 0x0C0297D0;            // gfx_mtx_push(matrix or 0)
constexpr uint32_t kMtxPop = 0x0C029780;             // gfx_mtx_pop(levels)
constexpr uint32_t kSetDrawScale = 0x0C02B420;       // gfx_set_ctx_1(value)
constexpr uint32_t kDrawModelFast = 0x0C1146EE;      // model_draw_index_fast(id)
constexpr uint32_t kDrawModelLerpFast = 0x0C1146F0;  // model_draw_index_lerp_fast(id, fraction)
constexpr uint32_t kFlushDirtyState = 0x0C114502;    // gfx_flush_dirty_state()
constexpr uint32_t kSlotState = 0x0C0AC750;          // match_get_slot_state(slot)
constexpr uint32_t kScreenWord = 0x0C12251A;         // gd_status_second_word_get()

// Context words.
constexpr uint32_t kCtxRing = 0x04, kCtxOptions = 0x0C, kCtxTeams = 0x4C, kCtxPlayers = 0xC4, kCtxClock = 0x34;
constexpr uint32_t kClockMatchMode = 4, kClockPhase = 10, kClockStep = 16;   // s16
constexpr uint32_t kClockFlags = 44;                                          // s32: bit 0 blink, bits 3/4 sides
constexpr uint32_t kOptionsFirstSide = 44, kOptionsSecondSide = 80;           // s8, -2 = not set
constexpr uint32_t kTeamLeader = 776;                                         // s32: index of the leading player

// Player record.
constexpr uint32_t kPlayerActive = 0;      // u32
constexpr uint32_t kPlayerIndex = 12;      // s8: index within the team
constexpr uint32_t kPlayerAltMarker = 13;  // s8: non-zero picks the smaller marker and the plain ring
constexpr uint32_t kPlayerSlot = 14;       // s8: team slot
constexpr uint32_t kPlayerScreenX = 1136, kPlayerScreenY = 1144;   // floats
constexpr uint32_t kPlayerState = 3328;    // pointer to the state record
constexpr uint32_t kStateHidden = 237;     // s8: non-zero blinks the marker

constexpr uint32_t kSlotMarkerModels = 0x0C12E86E;   // s16 per slot state
constexpr uint32_t kRingModel = 29051, kFrameModel = 29044, kFrameEdgeModel = 28885, kEventRingModel = 28884;
constexpr uint32_t kRingEntry = 14488;               // ring record: pointer to the current entry
constexpr uint32_t kEntryX = 8, kEntryZ = 16;
constexpr uint32_t kPlayerSlots = 22;

constexpr float kDepthScale = 100000.0f;
constexpr float kNearScale = 0x1.b43524p-17f;        // 1.3e-5 (0x375A1A92)

constexpr uint32_t kSavedBytes = 72;   // r8..r13, fr12..fr15, pr and 28 bytes of locals

// The per-player marker: a slot-state marker (unless suppressed) and a ring, both at the player's screen position.
void draw_player_marker(ContextPointer context, uint32_t player) {
    const uint32_t ctx = context.address;
    const uint32_t state = load<uint32_t>(player + kPlayerState);
    const uint32_t slot = static_cast<uint32_t>(load<int8_t>(player + kPlayerSlot));
    const uint32_t slotState = call_game<uint32_t>(kSlotState, slot);
    if (load<int8_t>(state + kStateHidden) != 0) {
        const int32_t flags = load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockFlags);
        if (flags % 2 != 0) return;   // blinks with the flags' low bit
    }
    if (load<uint32_t>(player + kPlayerActive) == 0) return;

    int32_t marker = load<int16_t>(kSlotMarkerModels + 2 * (slotState & 0xFF));
    bool leader = false;
    float depth, size;
    const uint32_t team = load<uint32_t>(ctx + kCtxTeams + 4 * load<int8_t>(player + kPlayerSlot));
    if (load<int8_t>(player + kPlayerIndex) == load<int32_t>(team + kTeamLeader)) {
        // The leader's marker shows only for the side the flags' bit 4 selects.
        const int32_t flags = load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockFlags);
        if (((flags >> 4) ^ load<int8_t>(player + kPlayerSlot)) & 1) marker = -1;
        depth = 0.0f;
        size = 3.75f;
        leader = true;
    } else {
        size = load<int8_t>(player + kPlayerAltMarker) == 0 ? 0x1.7d70a2p+1f : 0x1.ae1478p+0f;   // 2.98 / 1.68
        const int32_t flags = load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockFlags);
        depth = ((flags >> 3) & 1) == load<int8_t>(player + kPlayerSlot) ? 0x1.999998p-1f    // 0.8
                                                                         : 0x1.333332p+0f;  // 1.2
    }

    call_game(kMtxPush, 0u);
    float drawScale = kNearScale;
    gfx::vector_unit::translate(load<float>(player + kPlayerScreenX), -load<float>(player + kPlayerScreenY), -depth);
    matrix_steps::scale_columns(size, size, 1.0f);
    if (size > 1.0f) drawScale = drawScale * size;
    if (marker != -1) {
        call_game(kSetDrawScale, kNearScale);   // the unscaled factor, as the original passes it
        call_game(kDrawModelFast, static_cast<uint32_t>(marker));
    }

    constexpr float kRingSize = 0x1.4ccccc0p+1f;   // 2.6 (0x40266666)
    const float ringDepth = depth + -0x1.999998p+0f;   // 1.6 (0xBFCCCCCC) nearer
    const float ringScale = drawScale * kRingSize;
    if (leader) {
        gfx::vector_unit::translate(0.0f, 0.0f, ringDepth);
        matrix_steps::scale_columns(kRingSize, kRingSize, 1.0f);
        call_game(kSetDrawScale, ringScale);
        call_game(kDrawModelFast, kRingModel);
    } else if (load<int8_t>(player + kPlayerAltMarker) == 0) {
        // These rings lie turned by an eighth of a turn, with the view state flushed around them.
        constexpr uint32_t kEighthTurn = 8192;
        call_game(kFlushDirtyState);
        gfx::vector_unit::translate(0.0f, 0.0f, ringDepth);
        math::rotate_current_z(kEighthTurn);
        matrix_steps::scale_columns(kRingSize, kRingSize, 1.0f);
        call_game(kSetDrawScale, ringScale);
        call_game(kDrawModelFast, kRingModel);
        call_game(kFlushDirtyState);
    } else {
        constexpr float kAltRingDepth = -0x1.999998p-3f;   // -0.2 (0xBE4CCCCC)
        constexpr float kAltRingSize = 0x1.999998p+1f;     // 3.2 (0x404CCCCC)
        gfx::vector_unit::translate(0.0f, 0.0f, kAltRingDepth);
        matrix_steps::scale_columns(kAltRingSize, kAltRingSize, 1.0f);
        call_game(kSetDrawScale, drawScale * kAltRingSize);
        call_game(kDrawModelFast, kRingModel);
    }
    call_game(kMtxPop, 1u);
}

}  // namespace

void draw_slot_and_ring_models(float focal, ContextPointer context) {
    constexpr int16_t kOverlayMode = 3, kOverlayPhase = 2, kLastStep = 8;
    constexpr int8_t kSideNotSet = -2;
    constexpr float kScreenStep = 8.0f, kScreenTop = -170.0f;
    constexpr float kFrameScaleX = 0x1.dfd40ap-17f;   // 1.43e-5 (0x376FEA05)
    constexpr float kFrameScaleZ = 0x1.4f8b58p-17f;   // 1e-5 (0x3727C5AC)
    const uint32_t ctx = context.address;
    math::require_single_moves("hud_draw_slot_and_ring_models entered with FPSCR.SZ=1");
    GuestFrame frame(kSavedBytes);

    const uint32_t clock = load<uint32_t>(ctx + kCtxClock);
    if (load<int16_t>(clock + kClockMatchMode) != kOverlayMode) return;
    if (load<int16_t>(clock + kClockPhase) != kOverlayPhase) return;
    if (load<int16_t>(clock + kClockStep) > kLastStep) return;
    if (load<int8_t>(load<uint32_t>(ctx + kCtxOptions) + kOptionsFirstSide) == kSideNotSet) return;
    if (load<int8_t>(load<uint32_t>(ctx + kCtxOptions) + kOptionsSecondSide) == kSideNotSet) return;

    // The whole overlay sits just past the near plane: identity, moved to the screen word's row and the focal
    // depth, all scaled down by about 1e5.
    gfx::vector_unit::load_identity();
    const float depth = -focal / kDepthScale;
    uint32_t screenWord;
    {
        GuestFrame pushed(4);   // the original keeps the depth pushed across the call
        store<float>(pushed[0], depth);
        screenWord = call_game<uint32_t>(kScreenWord);
    }
    g_cpu.fpul = screenWord;
    const float row = -(static_cast<float>(static_cast<int32_t>(screenWord)) * kScreenStep) + kScreenTop;
    gfx::vector_unit::translate(0.0f, row / kDepthScale, depth);
    matrix_steps::scale_columns(kFrameScaleX, kNearScale, kFrameScaleZ);
    call_game(kMtxPush, 0u);

    for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
        draw_player_marker(context, load<uint32_t>(ctx + kCtxPlayers + 4 * slot));
    call_game(kMtxPop, 1u);

    // The screen frame.
    constexpr float kFrameDepth = -2.0f;
    constexpr float kEdgeScaleX = 0x1.f5c28ep-1f;   // 0.98 (0x3F7AE147)
    constexpr float kEdgeScaleY = 0x1.eb851ep-1f;   // 0.96 (0x3F75C28F)
    constexpr float kEdgeFraction = 0x1.666666p-2f; // 0.35 (0x3EB33333)
    call_game(kMtxPush, 0u);
    gfx::vector_unit::translate(0.0f, 0.0f, kFrameDepth);
    call_game(kSetDrawScale, kNearScale);
    call_game(kDrawModelFast, kFrameModel);
    matrix_steps::scale_columns(kEdgeScaleX, kEdgeScaleY, 1.0f);
    call_game(kDrawModelLerpFast, kFrameEdgeModel, kEdgeFraction);
    call_game(kMtxPop, 1u);

    // The event ring's current entry, on the ground plane (x, -z).
    constexpr float kEventRingDepth = -0x1.999998p-2f;  // -0.4 (0xBECCCCCC)
    constexpr float kEventRingSize = 8.0f;
    constexpr float kEventRingScale = 0x1.b43524p-14f;  // 1.04e-4 (0x38DA1A92)
    const uint32_t entry = load<uint32_t>(load<uint32_t>(ctx + kCtxRing) + kRingEntry);
    gfx::vector_unit::translate(load<float>(entry + kEntryX), -load<float>(entry + kEntryZ), kEventRingDepth);
    matrix_steps::scale_columns(kEventRingSize, kEventRingSize, 1.0f);
    call_game(kSetDrawScale, kEventRingScale);
    call_game(kDrawModelFast, kEventRingModel);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08DEEC, hud_draw_slot_and_ring_models, game::hud::draw_slot_and_ring_models)
