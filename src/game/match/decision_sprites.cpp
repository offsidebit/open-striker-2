// The banner of a pair decision (match_pair_decision_step): bordered panels whose alpha pulses with the match
// state's frame counter, and label sprites that slide in from the right, 24 units per frame for 10 frames, the
// labels 5 frames after the panels. With the flag set (the caller sets it for a kind-1 decision whose player's +14
// byte is at least 1) the kind-1 banner (two panels) shows until its frame 40, while the kind-2 panel and labels
// slide in from frames 30 and 35. Which decision each sprite names is not verified.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kDrawPanel = 0x0C0ED2E0;    // hud_draw_bordered_panel(centre, edge, border, x, y, w, h, alpha, z)
constexpr uint32_t kDrawSprite = 0x0C0ECE54;   // hud_draw_sprite_alpha(id, x, y, sx, sy, z, alpha)

constexpr uint32_t kPanelKind1 = 17868, kPanelKind2 = 17865, kPanelEdge = 17856;
constexpr uint32_t kLabelsKind1[2] = {19453, 19454}, kLabelsKind2[2] = {19451, 19452};

constexpr uint32_t kCtxState = 52;
constexpr uint32_t kStateFrameCounter = 44;    // u32

constexpr int32_t kSlideFrames = 10;
constexpr float kSlideStep = 24.0f;
constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;
constexpr float kPulseDivisor = 50.0f;
constexpr float kPulseFloor = 0x1.999998p-2f;  // 0.4 as the game stores it (0x3ECCCCCC)

constexpr float kBorder = 2.0f;
constexpr float kPanelWidth = 80.0f, kPanelHeight = 112.0f;
constexpr float kLabelY = 128.0f;

constexpr float kDepth7357 = 0x1.00e6aep-9f;   // 0x3B007357
constexpr float kDepthC739 = 0x1.018e72p-9f;   // 0x3B00C739
constexpr float kDepth1B1C = 0x1.023638p-9f;   // 0x3B011B1C
constexpr float kDepth6EFE = 0x1.02ddfcp-9f;   // 0x3B016EFE
constexpr float kDepthC2E2 = 0x1.0385c4p-9f;   // 0x3B01C2E2

// How far a sprite still is from its place: 24 units per frame left of the 10-frame slide, `frames` counted from
// the slide's start.
float slide_offset(int32_t frames) {
    const int32_t elapsed = frames > kSlideFrames ? kSlideFrames : frames;
    return static_cast<float>(kSlideFrames - elapsed) * kSlideStep;
}

// The panels' alpha: 0.4 .. 1.0, a triangle wave over 60 frames of the match state's counter (read at every panel).
float pulse_alpha(ContextPointer context) {
    const int32_t counter = load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateFrameCounter);
    const int32_t phase = game_mod(counter, kPulsePeriod) - kPulseMiddle;
    return std::fabs(static_cast<float>(phase)) / kPulseDivisor + kPulseFloor;
}

void draw_panel(ContextPointer context, uint32_t centre, float x, float y, float z) {
    const float alpha = pulse_alpha(context);
    call_game(kDrawPanel, centre, kPanelEdge, kBorder, x, y, kPanelWidth, kPanelHeight, alpha, z);
}

void draw_label(uint32_t id, float x, float z) { call_game(kDrawSprite, id, x, kLabelY, 1.0f, 1.0f, z, 1.0f); }

}  // namespace

// match_decision_draw_sprites(kind, frames since the decision, flag).
void decision_draw_sprites(int32_t kind, int32_t frames, uint32_t flag, ContextPointer context) {
    math::require_single_moves("match_decision_draw_sprites entered with FPSCR.SZ=1");
    constexpr uint32_t kFrameBytes = 11 * 4 + 12;   // r8..r13, fr12..fr15, pr and 12 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const float panelOffset = slide_offset(frames);
    const float labelOffset = slide_offset(frames - 5);
    const int32_t lateFrames = frames - 30;
    const int32_t lastFrames = frames - 35;

    if (flag != 0) {
        const int32_t lateElapsed = lateFrames > kSlideFrames ? kSlideFrames : lateFrames;
        if (lateElapsed != kSlideFrames) {
            draw_panel(context, kPanelKind1, panelOffset + 480.0f, 80.0f, kDepth6EFE);
            draw_panel(context, kPanelKind1, panelOffset + 496.0f, 96.0f, kDepthC2E2);
            draw_label(kLabelsKind1[0], labelOffset + 440.0f, kDepth1B1C);
            draw_label(kLabelsKind1[1], labelOffset + 536.0f, kDepth1B1C);
        }
        // The kind-2 panel slides in from frame 30 (its x written as the original's multiply-add), its labels from
        // frame 35.
        const float alpha = pulse_alpha(context);
        const float x = kSlideStep * static_cast<float>(kSlideFrames - lateElapsed) + 488.0f;
        call_game(kDrawPanel, kPanelKind2, kPanelEdge, kBorder, x, 88.0f, kPanelWidth, kPanelHeight, alpha, kDepthC739);
        const float lastOffset = slide_offset(lastFrames);
        draw_label(kLabelsKind2[0], lastOffset + 464.0f, kDepth7357);
        draw_label(kLabelsKind2[1], lastOffset + 544.0f, kDepth7357);
    } else if (kind == 1) {
        draw_panel(context, kPanelKind1, panelOffset + 488.0f, 88.0f, kDepth1B1C);
        draw_label(kLabelsKind1[0], labelOffset + 440.0f, kDepthC739);
        draw_label(kLabelsKind1[1], labelOffset + 536.0f, kDepthC739);
    } else if (kind == 2) {
        draw_panel(context, kPanelKind2, panelOffset + 488.0f, 88.0f, kDepth1B1C);
        draw_label(kLabelsKind2[0], labelOffset + 464.0f, kDepthC739);
        draw_label(kLabelsKind2[1], labelOffset + 544.0f, kDepthC739);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C00D4, match_decision_draw_sprites, game::match::decision_draw_sprites)
