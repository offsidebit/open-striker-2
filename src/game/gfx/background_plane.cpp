// The background plane (the PVR's ISP background polygon) and the background mode word next to its colours.
#include "abi.h"
#include "guest.h"
#include "sdk/functions.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBackgroundMode = 0x0C18A618;      // two-bit mode word
constexpr uint32_t kBackgroundColours = 0x0C18A61C;   // the three corner colours last set
constexpr uint32_t kDisplayMode = 0x0C1BED44;         // int16 +4 width, +6 height; +10 non-zero: width doubled

// One background vertex as Kamui takes it: a parameter word, x, y, 1/w, and the colour at +16 and +24.
constexpr uint32_t kVertexBytes = 32;
constexpr uint32_t kVertexParameter = 0, kVertexX = 4, kVertexY = 8, kVertexInverseW = 12;
constexpr uint32_t kVertexColour = 16, kVertexOffsetColour = 24;
constexpr uint32_t kVertexWord = 0xE0000000, kLastVertexWord = 0xF0000000;   // vertex, end of strip

// The original's frame: r12 and pr over 108 bytes of locals - three vertex pointers at +0, the vertices from +12.
constexpr uint32_t kFrameBytes = 116;
constexpr uint32_t kVertices = 12;

void store_vertex(uint32_t vertex, uint32_t parameter, float x, float y, float inverseW, uint32_t colour) {
    bus::store<uint32_t>(vertex + kVertexParameter, parameter);
    bus::store<float>(vertex + kVertexX, x);
    bus::store<float>(vertex + kVertexY, y);
    bus::store<float>(vertex + kVertexInverseW, inverseW);
    bus::store<uint32_t>(vertex + kVertexColour, colour);
    bus::store<uint32_t>(vertex + kVertexOffsetColour, colour);
}

}  // namespace

// Stores the two-bit background mode, with mode 1 stored as 0.
void gfx_set_two_bit_mode_word_1_maps_to_0(uint32_t mode) {
    mode &= 3;
    if (mode == 1) mode = 0;
    bus::store<uint32_t>(kBackgroundMode, mode);
}

// Sets the background plane at depth `w`: a triangle at (0, 0), (width, 0) and (0, height) of the display mode
// (width doubled when +10 is set) with the colours `topLeft`, `topRight` and `bottomLeft`, which are also kept.
void gfx_set_background_plane_with_corner_colours(uint32_t topLeft, uint32_t topRight, uint32_t bottomLeft, float w) {
    const GuestFrame frame(kFrameBytes);
    bus::store<uint32_t>(frame[112], g_cpu.r[12]);
    bus::store<uint32_t>(frame[108], g_cpu.pr);
    const float inverseW = 1.0f / w;
    const uint32_t first = frame[kVertices], second = first + kVertexBytes, third = second + kVertexBytes;
    bus::store<uint32_t>(kBackgroundColours + 0, topLeft);
    bus::store<uint32_t>(kBackgroundColours + 4, topRight);
    bus::store<uint32_t>(kBackgroundColours + 8, bottomLeft);
    store_vertex(first, kVertexWord, 0.0f, 0.0f, inverseW, topLeft);
    int32_t width = bus::load<int16_t>(kDisplayMode + 4);
    if (bus::load<int16_t>(kDisplayMode + 10) != 0) width = static_cast<int32_t>(static_cast<uint32_t>(width) << 1);
    store_vertex(second, kVertexWord, static_cast<float>(width), 0.0f, inverseW, topRight);
    const int32_t height = bus::load<int16_t>(kDisplayMode + 6);
    store_vertex(third, kLastVertexWord, 0.0f, static_cast<float>(height), inverseW, bottomLeft);
    bus::store<uint32_t>(frame[0], first);
    bus::store<uint32_t>(frame[4], second);
    bus::store<uint32_t>(frame[8], third);
    // The original leaves its last conversion in FPUL, which the next task created records.
    g_cpu.fpul = static_cast<uint32_t>(height);
    call::kmSetBackGroundPlane(frame[0], 0u);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C026130, gfx_set_two_bit_mode_word_1_maps_to_0, game::gfx::gfx_set_two_bit_mode_word_1_maps_to_0)
VS2_GAME_FUNCTION(0x0C026C10, gfx_set_background_plane_with_corner_colours,
                  game::gfx::gfx_set_background_plane_with_corner_colours)
