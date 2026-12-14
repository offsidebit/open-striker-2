// The per-frame HUD pass (hud_draw_main): view state for the HUD, the two timed title overlays of the special
// match mode 6, the slot markers, ring and power gauge, the stadium pass, the camera's view refresh and the
// end-of-tournament fireworks row.
//
// Register state: the original keeps its constants (1.0, 0.0, sizes, -10, 12) in the callee-saved fr12..fr15 and
// reads them back after its calls, which preserve them; none of its callees reads them. The apparent inputs that
// tools report for the callees are not real: the model drawers read XMTRX after a bank swap (gfx_mtx_push,
// gfx_mtx_transpose); math_mtx_postmultiply (inside camera_project_point and the stadium drawers) reads fr12 only to
// put it back; the vertex emitter's fr13/fr14 come from its own vertex-loading helper. gbr is the graphics
// library's base, read through gfx_flush_dirty_state and left as the caller set it. So every callee gets its inputs
// as arguments or through XMTRX, built here exactly as the original builds it.
#include "abi.h"
#include "display.h"
#include "guest.h"
#include "hud/matrix_steps.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSetViewOffsets = 0x0C0DE00A;      // cam_set_view_offsets(x, y, mode)
constexpr uint32_t kSetColor = 0x0C114A92;            // gfx_set_color_rgb01(r, g, b)
constexpr uint32_t kFlushDirtyState = 0x0C114502;     // gfx_flush_dirty_state()
constexpr uint32_t kSetOffset = 0x0C114C2C;           // gfx_set_offset_vec3(x, y, z)
constexpr uint32_t kSetFov = 0x0C11476A;              // camera_set_fov(angle)
constexpr uint32_t kGetModeFlags = 0x0C1147B0;        // gfx_get_mode_flags()
constexpr uint32_t kGetMatrixBlock = 0x0C11442C;      // gfx_get_matrix_block()
constexpr uint32_t kGetDrawState = 0x0C114238;        // gfx_get_view_matrix()
constexpr uint32_t kGetFocal = 0x0C1147B6;            // camera_get_focal()
constexpr uint32_t kSetDrawScale = 0x0C02B420;        // gfx_set_ctx_1(value)
constexpr uint32_t kProjectPoint = 0x0C10CE0C;        // camera_project_point(view, &x, &y, x, y, z, w, scale)
constexpr uint32_t kDrawModel = 0x0C1145A6;           // model_draw_index_unit(id)
constexpr uint32_t kDrawModelLerp = 0x0C1145A8;       // model_draw_index_lerp(id, fraction)
constexpr uint32_t kDrawModelLerpFast = 0x0C1146F0;   // model_draw_index_lerp_fast(id, fraction)
constexpr uint32_t kThirdPairMarker = 0x0C08C7D2;     // hud_marker_third_pair()
constexpr uint32_t kStadiumFrameUpdate = 0x0C0FD46C;  // stadium_frame_update(stadium)
constexpr uint32_t kProjectedSlotModels = 0x0C08D5E4; // hud_draw_projected_slot_models(slot, matrix block, focal)
constexpr uint32_t kSlotAndRingModels = 0x0C08DEEC;   // hud_draw_slot_and_ring_models(focal)
constexpr uint32_t kPowerGauge = 0x0C08E608;          // hud_draw_power_gauge(focal)
constexpr uint32_t kRingObjectModels = 0x0C071406;    // match_ring_draw_object_models(ring)
constexpr uint32_t kNoop = 0x0C08CE3A;                // hud_main_draw_hook_noop()
constexpr uint32_t kPlayersFrame = 0x0C08D21E;        // match_players_frame_update()
constexpr uint32_t kNotifyActiveObject = 0x0C071946;  // match_notify_active_object()
constexpr uint32_t kStadiumDispatch = 0x0C0FD132;     // stadium_frame_dispatch(stadium, mode)
constexpr uint32_t kComputeView = 0x0C09070A;         // camera_draw_flare_chain()

// Context words.
constexpr uint32_t kCtxRing = 0x04, kCtxOptions = 0x0C, kCtxStadium = 0x20, kCtxModeRecord = 0x24, kCtxClock = 0x34;
constexpr uint32_t kModeViewMode = 1, kModeViewY = 8, kModeViewX = 6;   // u8, u16, u16
constexpr uint32_t kModeStage = 2;                                      // u8
constexpr uint32_t kClockMatchMode = 4, kClockPhase = 16;               // s16
constexpr uint32_t kOptionsExcludedSlot = 35;                           // u8, 255 = none

constexpr uint32_t kHudPassCount = 0x0C2E46F8;    // s32: 0 skips the pass, 1 only counts it up
constexpr uint32_t kHudEnabled = 0x0C2D8228;      // s32
constexpr uint32_t kViewOffset = 0x0C2E4900;      // three floats
constexpr uint32_t kFrameCounter = 0x0C29E19E;    // u16
constexpr uint32_t kReplayMode = 0x0C29E168;      // s8
constexpr uint32_t kHudFov = 6144;

constexpr uint32_t kSavedBytes = 64;   // r8..r13, fr12..fr15, pr and 20 bytes of locals
constexpr uint32_t kLocalScreenX = 8, kLocalScreenY = 12, kLocalDepth = 16;

// Special mode 6: two overlays appear at frames of the timeline 0C141190 and stay for 120 frames.
constexpr int16_t kTitleMatchMode = 6;
constexpr uint32_t kTimeline = 0x0C141190;            // s16 frame numbers
constexpr uint32_t kBannerStart = 10, kBadgeStart = 4;  // byte offsets into the timeline
constexpr int32_t kOverlayFrames = 120;

int32_t frame_counter() { return load<uint16_t>(kFrameCounter); }

// The banner: grows in over its first 10 frames (x from 36.07 sliding by 0.8215 per remaining frame, scaled by a
// tenth per remaining frame), the draw scale follows the larger factor when it exceeds 1, and the banner model 29041
// is drawn with a fraction that cycles every 28 frames.
void draw_title_banner() {
    constexpr float kFullWidth = 0x1.06e148p+4f;    // 16.43 (0x418370A4)
    constexpr float kRestX = 0x1.208f5cp+5f;        // 36.07 (0x421047AE)
    constexpr float kFullHeight = 34.0f;
    constexpr float kSlide = 0x1.a49ba4p-1f;        // 0.8215 (0x3F524DD2)
    constexpr int32_t kGrowFrames = 10;
    constexpr float kGrowFramesF = 10.0f;
    constexpr float kGrowStep = 0x1.999998p-4f;     // 0.1 (0x3DCCCCCC)
    constexpr float kLift = 0x1.999998p-5f;         // 0.05 (0x3D4CCCCC)
    constexpr int32_t kCycle = 28, kCycleMiddle = 13;
    constexpr float kCycleScale = 80.0f, kCycleBase = 0.25f;
    constexpr uint32_t kBannerModel = 29041;
    const uint32_t start = kTimeline + kBannerStart;

    call_game(kFlushDirtyState);
    gfx::vector_unit::load_identity();
    float x = kRestX, width, height;
    if (frame_counter() >= load<int16_t>(start) + kGrowFrames) {
        height = kFullHeight;
        width = kFullWidth;
    } else {
        const int32_t remaining = load<int16_t>(start) - frame_counter() + kGrowFrames;
        g_cpu.fpul = static_cast<uint32_t>(remaining);
        const float r = static_cast<float>(remaining);
        x = kSlide * r + x;
        const float grow = (kGrowFramesF - r) * kGrowStep;
        width = grow * kFullWidth;
        height = grow * kFullHeight;
    }
    gfx::vector_unit::translate(x, kLift, 0.0f);
    matrix_steps::scale_columns(width, 1.0f, height);
    if (width > height) {
        if (width > 1.0f) call_game(kSetDrawScale, width);
    } else if (height > 1.0f) {
        call_game(kSetDrawScale, height);
    }

    const int32_t phase = game_mod(frame_counter() - load<int16_t>(start) + kGrowFrames, kCycle);
    const int32_t distance = phase - kCycleMiddle >= 0 ? phase - kCycleMiddle : kCycleMiddle - phase;
    g_cpu.fpul = static_cast<uint32_t>(distance);
    call_game(kDrawModelLerp, kBannerModel, static_cast<float>(distance) / kCycleScale + kCycleBase);
}

// The badge: placed at (-122, -125) at the focal depth, shrinking from 2 to 1 over its 120 frames (one 120th per
// frame), on a 64 x 16 base, model 29049.
void draw_title_badge() {
    constexpr float kShrinkStep = 0x1.111108p-7f;   // 1/120 (0x3C088884)
    constexpr float kBadgeX = -122.0f, kBadgeY = -125.0f;
    constexpr float kBaseWidth = 64.0f, kBaseHeight = 16.0f;
    constexpr uint32_t kBadgeModel = 29049;
    const uint32_t start = kTimeline + kBadgeStart;

    gfx::vector_unit::load_identity();
    const int32_t remaining = load<int16_t>(start) - frame_counter() + kOverlayFrames;
    g_cpu.fpul = static_cast<uint32_t>(remaining);
    const float size = kShrinkStep * static_cast<float>(remaining) + 1.0f;
    const float focal = call_game<float>(kGetFocal);
    gfx::vector_unit::translate(kBadgeX, kBadgeY, focal);
    matrix_steps::scale_columns(size, size, size);
    matrix_steps::scale_columns(kBaseWidth, kBaseHeight, 1.0f);
    call_game(kSetDrawScale, size * kBaseWidth);
    call_game(kDrawModel, kBadgeModel);
}

// Whether frame `frame` is inside the overlay window that starts at the timeline entry `start`.
bool in_window(int32_t frame, uint32_t start) {
    if (!(frame > load<int16_t>(start))) return false;
    return !(frame >= load<int16_t>(start) + kOverlayFrames);
}

// The end-of-tournament fireworks: on odd frames, four rows of eight shells, each projected to the screen from its
// row's start point (0C12E8DC, x/y/z) plus its index times the row's step (0C12E92C, dx/dz), and drawn there at
// depth -10, 12 times the size, with the shell's fraction from 0C12E90C.
void draw_fireworks(GuestFrame& frame) {
    constexpr float kDepth = -10.0f, kShellScale = 12.0f;
    constexpr uint32_t kRowStarts = 0x0C12E8DC, kRowStartStride = 12;
    constexpr uint32_t kRowSteps = 0x0C12E92C, kRowStepStride = 8;
    constexpr uint32_t kShellFractions = 0x0C12E90C;
    constexpr uint32_t kShellModel = 29040;
    constexpr int32_t kRows = 4, kShells = 8;

    store<float>(frame[kLocalDepth], kDepth);
    for (int32_t row = kRows - 1; row >= 0; --row) {
        const uint32_t start = kRowStarts + kRowStartStride * row;
        const uint32_t step = kRowSteps + kRowStepStride * row;
        for (int32_t shell = kShells - 1; shell >= 0; --shell) {
            if ((frame_counter() & 1) == 0) continue;
            uint32_t view;
            {
                PushedWords saved{frame[kLocalScreenY], frame[kLocalScreenX]};
                view = call_game<uint32_t>(kGetDrawState);
            }
            g_cpu.fpul = static_cast<uint32_t>(shell);
            const float n = static_cast<float>(shell);
            const float z = n * load<float>(step + 4) + load<float>(start + 8);
            const float x = n * load<float>(step) + load<float>(start);
            call_game(kProjectPoint, view, frame[kLocalScreenX], frame[kLocalScreenY], x, load<float>(start + 4), z,
                      0.0f, kDepth);
            matrix_steps::place_at(frame[kLocalScreenX]);
            matrix_steps::scale_columns(kShellScale, kShellScale, kShellScale);
            call_game(kSetDrawScale, kShellScale);
            call_game(kDrawModelLerpFast, kShellModel, load<float>(kShellFractions + 4 * shell));
        }
    }
}

}  // namespace

void draw_main(ContextPointer context) {
    constexpr int16_t kTournamentEndMode = 1;
    constexpr uint8_t kStageFireworks = 2, kStageView = 1;
    constexpr int32_t kFireworksFrom = 1150, kFireworksTo = 1730, kViewFrom = 1200;
    constexpr int8_t kReplayView = 5;
    constexpr int16_t kPhaseA = 19, kPhaseB = 10;
    constexpr uint8_t kNoSlot = 255, kStadiumKindNoView = 2;
    math::require_single_moves("hud_draw_main entered with FPSCR.SZ=1");
    note_match_hud_pass();   // --hud-edges (display.h)
    GuestFrame frame(kSavedBytes);
    const uint32_t ctx = context.address;

    const uint32_t modeRecord = load<uint32_t>(ctx + kCtxModeRecord);
    call_game(kSetViewOffsets, static_cast<uint32_t>(load<uint16_t>(modeRecord + kModeViewX)),
              static_cast<uint32_t>(load<uint16_t>(modeRecord + kModeViewY)),
              static_cast<uint32_t>(load<uint8_t>(modeRecord + kModeViewMode)));
    call_game(kSetColor, 1.0f, 1.0f, 1.0f);
    call_game(kFlushDirtyState);
    const int32_t passCount = load<int32_t>(kHudPassCount);
    if (passCount == 0) return;
    if (load<int32_t>(kHudEnabled) == 0) return;
    if (passCount == 1) {
        store<int32_t>(kHudPassCount, load<int32_t>(kHudPassCount) + 1);
        return;
    }

    call_game(kSetOffset, load<float>(kViewOffset), load<float>(kViewOffset + 4), load<float>(kViewOffset + 8));
    call_game(kSetFov, kHudFov);
    call_game(kThirdPairMarker);
    call_game(kStadiumFrameUpdate, load<uint32_t>(ctx + kCtxStadium));

    if (load<int16_t>(load<uint32_t>(ctx + kCtxClock) + kClockMatchMode) == kTitleMatchMode) {
        if (in_window(frame_counter(), kTimeline + kBannerStart)) draw_title_banner();
        if (in_window(frame_counter(), kTimeline + kBadgeStart)) draw_title_badge();
    }

    gfx::vector_unit::load_identity();
    call_game(kSetFov, call_game<uint32_t>(kGetModeFlags));
    call_game(kSetOffset, 1.0f, 0.0f, 0.0f);
    call_game(kFlushDirtyState);
    for (uint32_t slot = 0; slot < 2; ++slot) {
        const uint32_t block = call_game<uint32_t>(kGetMatrixBlock);
        float focal;
        {
            PushedWords saved{block};
            focal = call_game<float>(kGetFocal);
        }
        call_game(kProjectedSlotModels, slot, block, focal);
    }
    call_game(kSlotAndRingModels, call_game<float>(kGetFocal));
    call_game(kPowerGauge, call_game<float>(kGetFocal));

    call_game(kSetOffset, load<float>(kViewOffset), load<float>(kViewOffset + 4), load<float>(kViewOffset + 8));
    call_game(kSetFov, kHudFov);
    call_game(kRingObjectModels, load<uint32_t>(ctx + kCtxRing));
    call_game(kNoop);
    call_game(kPlayersFrame);
    call_game(kNotifyActiveObject);
    call_game(kStadiumDispatch, load<uint32_t>(ctx + kCtxStadium), 1u);

    // The camera's own view is recomputed in replays and in the phases 19 and 10, before the final stage, when no
    // slot is excluded and the stadium is not of kind 2.
    if (load<int8_t>(kReplayMode) == kReplayView ||
        load<int16_t>(load<uint32_t>(ctx + kCtxClock) + kClockPhase) == kPhaseA ||
        load<int16_t>(load<uint32_t>(ctx + kCtxClock) + kClockPhase) == kPhaseB) {
        if (load<uint8_t>(load<uint32_t>(ctx + kCtxModeRecord) + kModeStage) <= 1 &&
            load<uint8_t>(load<uint32_t>(ctx + kCtxOptions) + kOptionsExcludedSlot) == kNoSlot &&
            load<uint8_t>(load<uint32_t>(ctx + kCtxStadium)) != kStadiumKindNoView)
            call_game(kComputeView);
    }

    if (load<int16_t>(load<uint32_t>(ctx + kCtxClock) + kClockMatchMode) != kTournamentEndMode) return;
    const int32_t now = frame_counter();
    if (load<uint8_t>(load<uint32_t>(ctx + kCtxModeRecord) + kModeStage) == kStageFireworks && now > kFireworksFrom &&
        now < kFireworksTo) {
        draw_fireworks(frame);
        return;
    }
    if (load<uint8_t>(load<uint32_t>(ctx + kCtxModeRecord) + kModeStage) == kStageView && now > kViewFrom)
        call_game(kComputeView);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C874, hud_draw_main, game::hud::draw_main)
