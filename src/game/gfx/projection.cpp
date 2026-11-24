// The graphics library's view set-up: the perspective projection (projection matrix, frustum planes, depth range)
// and the screen window, and the screen-space margins the model drawers cull against, which depend on both.
//
// Under --widescreen the window and the projection are widened here (see display.h).
#include <iterator>

#include <cmath>

#include "abi.h"
#include "display.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::require_single_moves;

// Binary-angle math (1/65536 turn) of the math library.
constexpr uint32_t kTan = 0x0C027970;    // math_tan_u16(angle) -> float
constexpr uint32_t kAtan = 0x0C026FC0;   // math_atan_u16(value) -> angle
constexpr uint32_t kCos = 0x0C027130;    // math_cos_u16(angle) -> float
constexpr uint32_t kSin = 0x0C0276B0;    // math_sin_u16(angle) -> float

// The screen window as the drawers use it (floats). Under the half-resolution display mode the coordinates are
// stored doubled.
constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kViewportX0 = 0x0C18A8BC, kViewportY0 = 0x0C18A8C0;
// The same window exactly as given to gfx_set_viewport.
constexpr uint32_t kGivenWidth = 0x0C1AD5C0, kGivenHeight = 0x0C1AD5C4;
constexpr uint32_t kGivenX0 = 0x0C1AD5C8, kGivenY0 = 0x0C1AD5CC;

// Half the projected size of a unit at unit depth, horizontally and vertically (from the perspective), and the
// screen-edge margins per unit radius derived from them and the window: width * x, height * y, and the larger of
// the two.
constexpr uint32_t kHalfExtentX = 0x0C18A8A0, kHalfExtentY = 0x0C18A8A4;
constexpr uint32_t kEdgeMarginX = 0x0C1AD5B8, kEdgeMarginY = 0x0C1AD5BC, kEdgeMarginMax = 0x0C18A8A8;

// One-shot widening of the cull bounds: when non-zero, the next perspective set-up computes the half-extent with
// the half-angle's tangent multiplied by (1 + value), then clears it.
constexpr uint32_t kCullWideningX = 0x0C18A8AC, kCullWideningY = 0x0C18A8B0;

// Four frustum plane normals (x, y, z, w), at 16-byte steps: left/right (+-cos, 0, sin, 0) of the horizontal
// half-angle, then top/bottom (0, +-cos, sin, 0) of the vertical one.
constexpr uint32_t kFrustumPlanes = 0x0C1AD578, kPlaneBytes = 16;
constexpr uint32_t kPlaneX = 0, kPlaneY = 4, kPlaneZ = 8, kPlaneW = 12;

// The depth range, kept twice: for the line clipper and in the drawing parameter block.
constexpr uint32_t kClipNear = 0x0C20E19C, kClipFar = 0x0C20E1A0, kClipInverseNear = 0x0C20E1A4;
constexpr uint32_t kBlockNegatedNear = 0x0C1BED14, kBlockInverseNear = 0x0C1BED28;
constexpr uint32_t kBlockNear = 0x0C1BED2C, kBlockFar = 0x0C1BED30;

constexpr uint32_t kPostMultiply = 0x0C0293C0;     // math_mtx_postmultiply(matrix): current = current * matrix
constexpr uint32_t kComposeView = 0x0C02B490;      // gfx_compose_view_matrices

constexpr float kHalf = 0.5f;

// Width/height * half-extent: the screen-edge margins of the model drawers. Both callers keep the values in
// memory and read them back; the larger margin compares the stored x with the y just computed.
void update_edge_margins() {
    store<float>(kEdgeMarginX, load<float>(kViewportWidth) * load<float>(kHalfExtentX));
    const float marginY = load<float>(kViewportHeight) * load<float>(kHalfExtentY);
    store<float>(kEdgeMarginY, marginY);
    const float marginX = load<float>(kEdgeMarginX);
    store<float>(kEdgeMarginMax, marginX > marginY ? marginX : marginY);
}

void store_plane(uint32_t plane, float x, float y, float z) {
    store<float>(plane + kPlaneX, x);
    store<float>(plane + kPlaneY, y);
    store<float>(plane + kPlaneZ, z);
}

}  // namespace

// Sets the perspective from the aspect factor, the near and far distances and the horizontal field of view
// `angle` (1/65536 turn). The projection is the OpenGL-style matrix
//     cot(a/2)  0                  0                   0
//     0         aspect * cot(a/2)  0                   0
//     0         0                  (n + f) / (n - f)   2nf / (n - f)
//     0         0                  -1                  0
// multiplied onto the current matrix, after which the view matrices are rebuilt. The cull half-extents are
// cot * sec of the half-angles (each optionally widened once, see kCullWideningX), the frustum planes come from
// the horizontal half-angle and the vertical one atan(tan(a/2) / aspect).
void set_perspective(float aspect, float nearPlane, float farPlane, int32_t angle) {
    require_single_moves("gfx_set_perspective entered with FPSCR.SZ=1");
    if (display_is_wide()) {
        // x = cot(a/2), y = aspect * cot(a/2): widen the angle so tan(a/2) grows by k and raise the aspect by k, so
        // y (the vertical scale) is unchanged and the 4:3 area keeps its mapping.
        constexpr double kTurn = 2.0 * 3.14159265358979323846 / 65536.0;
        const double k = display_widening();
        const double half = static_cast<double>(angle) * 0.5 * kTurn;
        angle = static_cast<int32_t>(std::lround(std::atan(std::tan(half) * k) * 2.0 / kTurn));
        aspect = static_cast<float>(aspect * k);
    }
    // The original works in fr12..fr15 (restored on return) and still holds its values there when it multiplies
    // the matrix; math_mtx_postmultiply carries fr12..fr15 over its bank switch, so they are set as it had them.
    const SavedCalleeSavedFloats savedFloats;
    // Six saved registers, four saved floats and pr, then 88 bytes of locals with the matrix at +24.
    constexpr uint32_t kFrameBytes = 44 + 88, kMatrixOffset = 24;
    GuestFrame frame(kFrameBytes);

    const int32_t halfAngle = angle >> 1;
    const float cotangent = 1.0f / call_game<float>(kTan, halfAngle);

    float secantX;
    if (!(load<float>(kCullWideningX) == 0.0f)) {
        const float tangent = call_game<float>(kTan, halfAngle);
        const float widened = tangent * (load<float>(kCullWideningX) + 1.0f);
        secantX = 1.0f / call_game<float>(kCos, call_game<int32_t>(kAtan, widened));
    } else {
        secantX = 1.0f / call_game<float>(kCos, halfAngle);
    }

    const float scaleY = aspect * cotangent;
    float tangentY = 1.0f / scaleY;
    if (!(load<float>(kCullWideningY) == 0.0f)) {
        const float tangent = call_game<float>(kTan, call_game<int32_t>(kAtan, tangentY));
        tangentY = tangent * (load<float>(kCullWideningY) + 1.0f);
    }
    const float secantY = 1.0f / call_game<float>(kCos, call_game<int32_t>(kAtan, tangentY));

    store<float>(kCullWideningX, 0.0f);
    store<float>(kCullWideningY, 0.0f);
    store<float>(kHalfExtentX, cotangent * secantX * kHalf);
    store<float>(kHalfExtentY, scaleY * secantY * kHalf);
    update_edge_margins();

    // The vertical half-angle goes through a float and back (exact for a 16-bit angle).
    const int32_t atanY = call_game<int32_t>(kAtan, call_game<float>(kTan, halfAngle) / aspect);
    const int32_t halfAngleY = static_cast<int32_t>(op_ftrc(static_cast<float>(atanY)));
    const uint32_t left = kFrustumPlanes, right = left + kPlaneBytes;
    const uint32_t top = right + kPlaneBytes, bottom = top + kPlaneBytes;
    const float cosX = call_game<float>(kCos, halfAngle);
    const float sinX = call_game<float>(kSin, halfAngle);
    store_plane(left, cosX, 0.0f, sinX);
    store_plane(right, -cosX, 0.0f, sinX);
    const float cosY = call_game<float>(kCos, halfAngleY);
    const float sinY = call_game<float>(kSin, halfAngleY);
    store_plane(top, 0.0f, cosY, sinY);
    store_plane(bottom, 0.0f, -cosY, sinY);
    for (const uint32_t plane : {right, left, bottom, top}) store<float>(plane + kPlaneW, 0.0f);

    const float depth = nearPlane - farPlane;
    const float projection[vector_unit::kMatrixWords] = {
        cotangent, 0.0f,   0.0f,
        0.0f,                                       // column 0
        0.0f,      scaleY, 0.0f,
        0.0f,                                          // column 1
        0.0f,      0.0f,   (nearPlane + farPlane) / depth,
        -1.0f,                 // column 2
        0.0f,      0.0f,   nearPlane * farPlane * 2.0f / depth,
        0.0f,             // column 3
    };
    const uint32_t matrix = frame[kMatrixOffset];
    for (int i = 0; i < vector_unit::kMatrixWords; ++i)
        store<float>(matrix + 4 * static_cast<uint32_t>(i), projection[i]);

    const float inverseNear = 1.0f / nearPlane;
    store<float>(kClipNear, nearPlane);
    store<float>(kClipFar, farPlane);
    store<float>(kClipInverseNear, inverseNear);
    store<float>(kBlockNear, nearPlane);
    store<float>(kBlockNegatedNear, -nearPlane);
    store<float>(kBlockFar, farPlane);
    store<float>(kBlockInverseNear, inverseNear);

    g_cpu.fr.f[12] = scaleY;
    g_cpu.fr.f[13] = -nearPlane;
    g_cpu.fr.f[14] = 1.0f;
    g_cpu.fr.f[15] = 0.0f;
    call_game(kPostMultiply, matrix);
    call_game(kComposeView);
}

// Sets the screen window (x0, y0, width, height): stores it as given and as the drawers use it (doubled under the
// half-resolution display mode: horizontally always, vertically only while the display is at most 240 lines),
// updates the edge margins and the screen matrix, and sets the tile accelerator's clip rectangle from the
// window, clamped to the display. In the 1.03..1.17 display stretch mode the clip rectangle's top and bottom are
// stretched by that factor.
void set_viewport(float x0, float y0, float width, float height) {
    require_single_moves("gfx_set_viewport entered with FPSCR.SZ=1");
    // The game asks for its whole 640-unit screen; a wider display gets a window widened symmetrically around the
    // 4:3 centre, so everything the extra width shows is projected, kept and drawn.
    if (display_is_wide() && x0 == 0.0f && width == kScreenWidth) {
        x0 = -display_margin();
        width = display_width();
    }
    constexpr uint32_t kDisplayWidth = 0x0C1BED48;     // s16: display size in pixels, the clip rectangle's limit
    constexpr uint32_t kDisplayHeight = 0x0C1BED4A;    // s16
    constexpr uint32_t kHalfResolution = 0x0C1BED4E;   // s16: non-zero when window coordinates are doubled
    constexpr int32_t kMaxDoubledHeight = 480;
    constexpr float kDoubling = 2.0f;
    constexpr uint32_t kScreenMatrix = 0x0C02AF00, kScreenMatrixBuffer = 0x0C1AD538;   // gfx_screen_matrix(buffer)
    constexpr uint32_t kSetClipRect = 0x0C04B082;      // ta_set_clip_rect(x0, y0, x1, y1)
    constexpr uint32_t kStretchEnabled = 0x0C1AC0F4;   // word: 1 = stretch the clip rectangle vertically
    constexpr uint32_t kStretchLevel = 0x0C18A614;     // word: selects the factor below
    constexpr uint32_t kClipMode = 0x0C1AC110;         // word: 4 = clip to the window's far edges inclusive
    constexpr int32_t kInclusiveEdges = 4;
    constexpr float kStretchFactors[] = {0x1.0872B0p+0f, 0x1.10E560p+0f, 0x1.199998p+0f, 0x1.220C48p+0f,
                                         0x1.2A7EF8p+0f};   // 1.033, 1.066, 1.1, 1.133, 1.166 as stored

    float storedY0 = y0, storedHeight = height;
    if (load<int16_t>(kHalfResolution) != 0) {
        const int32_t doubledLines = static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(kDisplayHeight)) << 1);
        if (!(doubledLines > kMaxDoubledHeight)) {
            storedHeight = height * kDoubling;
            storedY0 = y0 * kDoubling;
        }
    }
    store<float>(kGivenX0, x0);
    store<float>(kGivenY0, y0);
    store<float>(kGivenWidth, width);
    store<float>(kGivenHeight, height);
    store<float>(kViewportY0, storedY0);
    store<float>(kViewportHeight, storedHeight);
    if (load<int16_t>(kHalfResolution) != 0) {
        store<float>(kViewportX0, x0 * kDoubling);
        store<float>(kViewportWidth, width * kDoubling);
    } else {
        store<float>(kViewportX0, x0);
        store<float>(kViewportWidth, width);
    }
    update_edge_margins();
    {
        GuestFrame frame(20);   // four saved floats and pr
        call_game(kScreenMatrix, kScreenMatrixBuffer);
    }

    // The clip rectangle, from the window as given (not doubled): negative edges become 0, edges at or beyond the
    // display size become the size.
    auto clamp = [](int32_t edge, int32_t limit) { return edge < 0 ? 0 : edge >= limit ? limit : edge; };
    int32_t left = static_cast<int32_t>(op_ftrc(x0));
    int32_t top = static_cast<int32_t>(op_ftrc(y0));
    int32_t right = static_cast<int32_t>(op_ftrc(x0 + width));
    int32_t bottom = static_cast<int32_t>(op_ftrc(y0 + height));
    const int32_t displayWidth = load<int16_t>(kDisplayWidth);
    left = clamp(left, displayWidth);
    right = clamp(right, displayWidth);
    const int32_t displayHeight = load<int16_t>(kDisplayHeight);
    top = clamp(top, displayHeight);
    bottom = clamp(bottom, displayHeight);
    const int32_t lastColumn = right - 1, lastRow = bottom - 1;

    GuestFrame frame(28);   // five saved registers, a saved float and pr
    const int32_t stretchEnabled = load<int32_t>(kStretchEnabled);
    const int32_t clipMode = load<int32_t>(kClipMode);
    if (stretchEnabled == 1) {
        float stretch = 1.0f;
        const int32_t level = load<int32_t>(kStretchLevel);
        if (level >= 0 && level < static_cast<int32_t>(std::size(kStretchFactors))) stretch = kStretchFactors[level];
        auto stretched = [stretch](int32_t row) {
            return static_cast<int32_t>(op_ftrc(static_cast<float>(row) * stretch));
        };
        const int32_t stretchedTop = stretched(top);
        if (clipMode == kInclusiveEdges) {
            call_game(kSetClipRect, left, stretchedTop, right, stretched(bottom));
        } else {
            call_game(kSetClipRect, left, stretchedTop, lastColumn, stretched(lastRow));
        }
    } else if (clipMode == kInclusiveEdges) {
        call_game(kSetClipRect, left, top, right, bottom);
    } else {
        call_game(kSetClipRect, left, top, lastColumn, lastRow);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02A830, gfx_set_perspective, game::gfx::set_perspective)
VS2_GAME_FUNCTION(0x0C02AFE0, gfx_set_viewport, game::gfx::set_viewport)
