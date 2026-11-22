// The two goals: each is drawn only when a point just behind its goal line projects onto the screen.
//
// Register protocol. The original keeps its working values (focal length, screen half width, the line widths 32 and
// 1) in fr12..fr15, which it saves on entry and restores on exit; this rewrite keeps them in locals and leaves those
// registers alone. Two places see the difference and are mirrored:
//  * math_mtx_postmultiply copies the caller's fr12 to FPUL and restores fr12..fr15 into the bank that becomes the
//    front one (it leaves the banks switched - math::multiply_current_by does the same). At the first multiply the
//    original's fr12 is still the entry value, as in the rewrite; at the second one it holds the screen half width,
//    so FPUL is set to that value's bits afterwards.
//  * The front-bank fr12..fr15 seen by the callees in between differ, but none of them reads them except to save and
//    restore them (model_draw_index_unit, effect_draw_model, gfx_get_matrix_block, the line-state setters and the
//    line drawer were checked with a bank-aware liveness pass: their only float inputs are fr4 arguments and XMTRX).
// The `frchg` blocks of the original write the back bank, i.e. XMTRX: they are the matrix writes below.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kFocal = 0x0C1147B6;            // camera_get_focal() -> float
constexpr uint32_t kMatrixBlock = 0x0C11442C;      // gfx_get_matrix_block() -> view matrix
constexpr uint32_t kDrawModel = 0x0C1145A6;        // model_draw_index_unit(id)
constexpr uint32_t kDrawEffect = 0x0C0CBB1A;       // effect_draw_model(effect)
constexpr uint32_t kLineStateA = 0x0C02D3E0;       // gfx_set_line_segment_length(float)
constexpr uint32_t kLineStateB = 0x0C02D3F0;       // gfx_set_line_width(float)
constexpr uint32_t kDrawLineList = 0x0C02D3A0;     // gfx_draw_line_list_default(list)

constexpr uint32_t kViewPullBack = 0x0C16EA94;     // x, y, z: the translation the visibility point is seen through
constexpr uint32_t kGoalPositive = 0x0C16EAA0;     // x, y, z: the goal at x = +52.375
constexpr uint32_t kGoalNegative = 0x0C16EAAC;     // x, y, z: the goal at x = -52.375
constexpr uint32_t kNetLinesPositive = 0x0C16EA0C, kNetLinesNegative = 0x0C16EA50;
constexpr uint32_t kNetEffects = 0x0C2DDFD0;       // u32[4]: effect records drawn with the full goal
constexpr uint32_t kNetEffectCount = 4;
constexpr uint32_t kScreenHalfWidth = 0x0C0F97D8;  // float 320, patched by the widescreen mode
constexpr float kScreenHalfHeight = 240.0f;
constexpr float kBehindGoalLine = 0x1.A99998p+5f;  // 53.2 (0x4254CCCC); the goal lines are at +-52.375
constexpr float kLineWidthA = 32.0f, kLineWidthB = 1.0f;

constexpr uint32_t kGoalModelSimple = 28848, kGoalModelFull = 28849;
constexpr uint32_t kHalfTurn = 32768;

constexpr uint32_t kCtxCamera = 0x1C, kCtxSideRecord = 0x18;   // context: camera record; record whose +8 is a side
constexpr uint32_t kCameraX = 0, kCameraMode = 176;      // camera record: x; u8 camera mode
constexpr uint32_t kModeGoalSide = 8;                    // u8 in the context's +24 record: which goal mode 7 shows
constexpr uint8_t kCameraModeFour = 4, kCameraModeSeven = 7;

// prologue: r8..r13, fr12..fr15, pr and 16 bytes of locals
constexpr uint32_t kFrameBytes = 6 * 4 + 4 * 4 + 4 + 16;

// The current matrix becomes the identity rotation translated to the three floats at `position`; the bottom row
// keeps the current matrix's.
void place_at(uint32_t position) {
    float* m = math::current_matrix();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    m[12] = load<float>(position);
    m[13] = load<float>(position + 4);
    m[14] = load<float>(position + 8);
}

struct ViewPoint {
    float x, y, z;
};

// The point (x, 1, 0) seen through view * Translate(pull-back): the product replaces the current matrix and its
// translation column becomes the projected point, as the original leaves them.
ViewPoint project_behind_goal(float x) {
    place_at(kViewPullBack);
    math::multiply_current_by(call_game<uint32_t>(kMatrixBlock));
    float* m = math::current_matrix();
    math::store_column(m, 3, math::transform(m, {x, kLineWidthB, 0.0f, 1.0f}));
    return {m[12], m[13], m[14]};
}

bool on_screen(ViewPoint p, float focal, float screenHalfWidth) {
    if (!(0.0f > p.z)) return false;
    if (!(screenHalfWidth > std::fabs(p.x * focal / p.z))) return false;
    return kScreenHalfHeight > std::fabs(p.y * focal / p.z);
}

// The full goal: its model, the net effects and the net's line list drawn through the view matrix.
void draw_full_goal(uint32_t netLines) {
    call_game(kDrawModel, kGoalModelFull);
    for (uint32_t i = 0; i < kNetEffectCount; ++i) call_game(kDrawEffect, load<uint32_t>(kNetEffects + 4 * i));
    gfx::vector_unit::load_matrix(call_game<uint32_t>(kMatrixBlock));
    call_game(kLineStateB, kLineWidthB);
    call_game(kLineStateA, kLineWidthA);
    call_game(kDrawLineList, netLines);
}

}  // namespace

// stadium_draw_section_if_visible: for the goal at +x, then the one at -x, the point 53.2 units out (just behind the
// goal line) is projected; when it is in front of the camera and inside the screen the goal is drawn - the simple
// model when the camera is on the other half of the pitch (outside camera modes 4 and 7), else the full goal with its
// net. In camera mode 7 only one goal is drawn, chosen by the byte +8 of the context's +24 record (1: the -x goal).
void draw_goals_if_visible(ContextPointer context) {
    math::require_single_moves("stadium_draw_section_if_visible entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    const float focal = call_game<float>(kFocal);
    const uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
    const uint8_t cameraMode = load<uint8_t>(camera + kCameraMode);
    const bool notModeSeven = cameraMode != kCameraModeSeven;
    const bool simpleAllowed = cameraMode != kCameraModeFour && notModeSeven;

    const ViewPoint positive = project_behind_goal(kBehindGoalLine);
    const float screenHalfWidth = load<float>(kScreenHalfWidth);
    if (on_screen(positive, focal, screenHalfWidth) &&
        (notModeSeven || load<uint8_t>(load<uint32_t>(context.address + kCtxSideRecord) + kModeGoalSide) != 1)) {
        place_at(kGoalPositive);
        if (0.0f > load<float>(load<uint32_t>(context.address + kCtxCamera) + kCameraX) && simpleAllowed)
            call_game(kDrawModel, kGoalModelSimple);
        else
            draw_full_goal(kNetLinesPositive);
    }

    const ViewPoint negative = project_behind_goal(-kBehindGoalLine);
    uint32_t widthBits;
    std::memcpy(&widthBits, &screenHalfWidth, sizeof widthBits);
    g_cpu.fpul = widthBits;    // the multiply saved the original's fr12, which held the screen half width
    if (!on_screen(negative, focal, screenHalfWidth)) return;
    if (!notModeSeven && load<uint8_t>(load<uint32_t>(context.address + kCtxSideRecord) + kModeGoalSide) == 0) return;
    place_at(kGoalNegative);
    math::rotate_current_y(kHalfTurn);
    if (load<float>(load<uint32_t>(context.address + kCtxCamera) + kCameraX) > 0.0f && simpleAllowed)
        call_game(kDrawModel, kGoalModelSimple);
    else
        draw_full_goal(kNetLinesNegative);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F96A0, stadium_draw_goals_if_visible, game::stadium::draw_goals_if_visible)
