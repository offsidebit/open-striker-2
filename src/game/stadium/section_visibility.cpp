// Whether a stand section is in view: a list of bounding spheres tested against the camera.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {

// stadium_section_visible(spheres, view, tanHalfAngle, focal): `spheres` is a list of 16-byte entries {x, y, z,
// radius} ended by x = -1000.
//  * If the camera (context +28: x/y/z) is inside any sphere the section counts as not in view (0).
//  * Otherwise each sphere centre is projected through Translate(pullBack) * view, where pullBack is the vector at
//    0C19A2C8 whose z is first set to -k * radius / tanHalfAngle (k = 1 in match phase 2, else 1.75): the sphere is
//    in view (1) when that point is in front of the camera and within the screen (|x|, |y| below 320 and 240 in
//    focal units).
// The original builds the translation in XMTRX itself: only its rotation part and translation column are written,
// its bottom row keeps the current matrix's. The product replaces the current matrix, its translation column is
// then overwritten with the projected centre, and each tested sphere leaves FPSCR.FR toggled once (the multiply's
// bank switch) - all mirrored here.
int32_t section_visible(ContextPointer context, uint32_t spheres, uint32_t view, float tanHalfAngle, float focal) {
    constexpr float kListEnd = -1000.0f;
    constexpr uint32_t kEntrySize = 16;
    constexpr uint32_t kCtxCamera = 0x1C, kCtxClock = 0x34, kClockPhase = 16;
    constexpr int16_t kPhaseTight = 2;
    constexpr uint32_t kPullBack = 0x0C19A2C8;               // three floats
    constexpr uint32_t kScreenHalfWidth = 0x0C0F9458;        // float 320, patched by the widescreen mode
    constexpr float kScreenHalfHeight = 240.0f;

    const uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
    for (uint32_t entry = spheres; !(load<float>(entry) == kListEnd); entry += kEntrySize) {
        const float radius = load<float>(entry + 12);
        const float dx = load<float>(camera) - load<float>(entry);
        const float dy = load<float>(camera + 4) - load<float>(entry + 4);
        const float dz = load<float>(camera + 8) - load<float>(entry + 8);
        if (radius * radius > dx * dx + dy * dy + dz * dz) return 0;
    }

    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    const float margin = load<int16_t>(clock + kClockPhase) == kPhaseTight ? -1.0f : -1.75f;
    const float screenHalfWidth = load<float>(kScreenHalfWidth);
    uint32_t focalBits;
    std::memcpy(&focalBits, &focal, sizeof focalBits);

    for (uint32_t entry = spheres; !(load<float>(entry) == kListEnd); entry += kEntrySize) {
        store<float>(kPullBack + 8, margin * load<float>(entry + 12) / tanHalfAngle);
        float* m = math::current_matrix();
        m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
        m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
        m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
        m[12] = load<float>(kPullBack), m[13] = load<float>(kPullBack + 4), m[14] = load<float>(kPullBack + 8);
        math::multiply_current_by(view);
        g_cpu.fpul = focalBits;    // the multiply saved the original's fr12, which held the focal length

        const math::Vec4 eye = math::transform(math::current_matrix(), {load<float>(entry), load<float>(entry + 4),
                                                                        load<float>(entry + 8), 1.0f});
        g_cpu.fr.f[4] = eye.x, g_cpu.fr.f[5] = eye.y, g_cpu.fr.f[6] = eye.z, g_cpu.fr.f[7] = eye.w;
        math::store_column(math::current_matrix(), 3, eye);

        if (!(0.0f > eye.z)) continue;
        if (!(screenHalfWidth > std::fabs(eye.x * focal / eye.z))) continue;
        if (!(kScreenHalfHeight > std::fabs(eye.y * focal / eye.z))) continue;
        return 1;
    }
    return 0;
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F9336, stadium_section_visible, game::stadium::section_visible)
