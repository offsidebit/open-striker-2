// hud_project_point_marker: projects a point with the camera and fills a marker record with its screen position,
// two sizes (the projection's depth scaled, and that over the sine of the camera's pitch) and a tag.
//
// Register state: the original saves r12, r13, fr12..fr15 and pr and keeps 52 bytes of locals (an 80-byte frame);
// camera_project_point writes the screen x and y into the locals at +4 and +0. fr14 holds 0 across the calls and
// fr12, fr13, fr15 the camera offsets and the depth size when the context's angle routine runs; they are set here as
// the original left them (SavedCalleeSavedFloats restores them, as its epilogue does).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kProjectPoint = 0x0C10CE0C;   // camera_project_point(view, &x, &y, x, y, z, w, focal) -> depth

constexpr uint32_t kFrameBytes = 80;             // r12, r13, fr12..fr15, pr and 52 bytes of locals
constexpr uint32_t kScreenY = 0, kScreenX = 4;   // frame offsets the projection writes

constexpr uint32_t kContextCamera = 28;          // context word: the camera
// Camera floats: its position (+0, +4, +8) and the point it looks at (+24, +28, +32).
constexpr uint32_t kCameraX = 0, kCameraY = 4, kCameraZ = 8;
constexpr uint32_t kTargetX = 24, kTargetY = 28, kTargetZ = 32;

// The marker record.
constexpr uint32_t kTag = 144;                   // word: the caller's tag
constexpr uint32_t kDepthSize = 148;             // word: -(scale * depth), at most 255 (unsigned)
constexpr uint32_t kPitchSize = 152;             // word: the same over the pitch's sine, at most 255 (unsigned)
constexpr uint32_t kMarkerX = 156, kMarkerY = 160;   // floats: screen position, clamped to +-4096
constexpr uint32_t kExtra = 164;                 // float: the caller's last float, as it is
constexpr uint32_t kSizeLimit = 255;

constexpr float kMinSquared = 0x1.ad7f28p-24f;   // 1e-7 (0x33D6BF94): below it the distance is taken as 0
constexpr float kMinSine = 0x1.47ae14p-7f;       // 0.01 (0x3C23D70A)
constexpr float kCentreX = 320.0f;               // 0x43A00000
constexpr float kCentreY = 240.0f;               // 0x43700000
constexpr float kScreenLimit = 4096.0f;          // 0x45800000
constexpr float kScreenLimitLow = -4096.0f;      // 0xC5800000

}  // namespace

void project_point_marker(ContextPointer context, uint32_t marker, uint32_t tag, uint32_t view, float scale,
                          float focal, float x, float y, float z, float extra) {
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);

    g_cpu.fr.f[14] = 0.0f;   // fldi0 fr14, kept for the depth offset and the zero distance
    const float depth =
        call_game<float>(kProjectPoint, view, frame[kScreenX], frame[kScreenY], x, y, z, 0.0f, focal);
    store<uint32_t>(marker + kTag, tag);
    const float size = -(scale * depth);
    g_cpu.fpul = op_ftrc(size);
    store<uint32_t>(marker + kDepthSize, g_cpu.fpul);

    // The camera's pitch: the angle of its height drop over its horizontal distance to the point it looks at.
    uint32_t camera = load<uint32_t>(context.address + kContextCamera);
    const float dz = load<float>(camera + kTargetZ) - load<float>(camera + kCameraZ);
    const float dx = load<float>(camera + kTargetX) - load<float>(camera + kCameraX);
    const float squared = dx * dx + dz * dz;   // fmul then fmac: two roundings
    camera = load<uint32_t>(context.address + kContextCamera);
    const float distance = kMinSquared > squared ? 0.0f : std::sqrt(squared);
    const float height = load<float>(camera + kTargetY) - load<float>(camera + kCameraY);
    g_cpu.fr.f[12] = dz;
    g_cpu.fr.f[13] = dx;
    g_cpu.fr.f[15] = size;
    const uint32_t pitch = static_cast<uint16_t>(context_angle(context, height, distance));

    g_cpu.fpul = pitch;
    float sine = math::fsca_sin_cos(pitch).sin;
    if (kMinSine > sine) sine = kMinSine;
    g_cpu.fr.f[15] = size / sine;
    g_cpu.fpul = op_ftrc(g_cpu.fr.f[15]);
    store<uint32_t>(marker + kPitchSize, g_cpu.fpul);

    if (load<uint32_t>(marker + kDepthSize) > kSizeLimit) store<uint32_t>(marker + kDepthSize, kSizeLimit);
    if (load<uint32_t>(marker + kPitchSize) > kSizeLimit) store<uint32_t>(marker + kPitchSize, kSizeLimit);

    float screenX = load<float>(frame[kScreenX]) + kCentreX;
    float screenY = kCentreY - load<float>(frame[kScreenY]);
    if (screenX > kScreenLimit) screenX = kScreenLimit;
    if (kScreenLimitLow > screenX) screenX = kScreenLimitLow;
    if (screenY > kScreenLimit) screenY = kScreenLimit;
    if (kScreenLimitLow > screenY) screenY = kScreenLimitLow;
    store<float>(marker + kMarkerX, screenX);
    store<float>(marker + kMarkerY, screenY);
    store<float>(marker + kExtra, extra);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0932F2, hud_project_point_marker, game::hud::project_point_marker)
