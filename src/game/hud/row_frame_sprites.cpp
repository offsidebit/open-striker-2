// Two frames drawn around a row of a menu/results panel: three sprite rows at y = 8 * row, 8 * (row + 1) (4 units
// high: the sides) and 8 * (row + 5), each with a left piece at x 36, a 69-wide middle at x 42 and a right piece at
// x 592, drawn with hud_draw_sprite_alpha at depth 0.8 * the layer 0 scale.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kGetScale = 0x0C122638;         // sprite_layer_get_scale(layer) -> float
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kFrameBytes = 44;  // three registers, fr12..fr15, pr and three local floats
constexpr float kRowHeight = 8.0f;
constexpr float kLeftX = 36.0f, kMiddleX = 42.0f, kRightX = 592.0f;
constexpr float kMiddleWidth = 69.0f, kSideHeight = 4.0f, kOne = 1.0f;
const float kDepthScale = 0x1.999998p-1f;          // 0.8, one ulp below 0.8f (0x3F4CCCCC)

// The compiler's unsigned-to-float conversion: convert as signed, then add 2^32 when the top bit was set
// (a copy of the one in gfx/model_motion.cpp).
float unsigned_to_float(uint32_t value) {
    constexpr float kTwoTo32 = 4294967296.0f;
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result += kTwoTo32;
    return result;
}

// One sprite at depth `scale` * the layer 0 scale.
void draw(uint32_t asset, float x, float y, float width, float height, float scale, float alpha) {
    const float depth = call_game<float>(kGetScale, 0u) * scale;
    call_game<void>(kDrawSpriteAlpha, asset, x, y, width, height, depth, alpha);
}

// The frame's three rows (assets: top left, middle, right; side left, right; bottom left, middle, right). The y of
// each row is kept in a frame word (`top`, `side`, `bottom`) as the originals do.
void draw_frame(uint32_t row, uint32_t top, uint32_t side, uint32_t bottom, const uint32_t (&assets)[8], float alpha) {
    store<float>(top, unsigned_to_float(row) * kRowHeight);
    draw(assets[0], kLeftX, load<float>(top), kOne, kOne, kDepthScale, alpha);
    draw(assets[1], kMiddleX, load<float>(top), kMiddleWidth, kOne, kDepthScale, alpha);
    draw(assets[2], kRightX, load<float>(top), kOne, kOne, kDepthScale, alpha);
    store<float>(side, unsigned_to_float(row + 1) * kRowHeight);
    draw(assets[3], kLeftX, load<float>(side), kOne, kSideHeight, kDepthScale, alpha);
    draw(assets[4], kRightX, load<float>(side), kOne, kSideHeight, kDepthScale, alpha);
    store<float>(bottom, unsigned_to_float(row + 5) * kRowHeight);
    draw(assets[5], kLeftX, load<float>(bottom), kOne, kOne, kDepthScale, alpha);
    draw(assets[6], kMiddleX, load<float>(bottom), kMiddleWidth, kOne, kDepthScale, alpha);
    draw(assets[7], kRightX, load<float>(bottom), kOne, kOne, kDepthScale, alpha);
}

}  // namespace

// match_draw_sprite_scaled (row): the frame with sprites 20531/20536/20533, 20534/20535, 20530/20529/20532 at 0.7
// alpha.
void match_draw_sprite_scaled(uint32_t row) {
    constexpr uint32_t kAssets[8] = {20531, 20536, 20533, 20534, 20535, 20530, 20529, 20532};
    const float kAlpha = 0x1.666666p-1f;  // 0.7 (0x3F333333)
    const GuestFrame frame(kFrameBytes);
    draw_frame(row, frame[4], frame[8], frame[0], kAssets, kAlpha);
}

// match_draw_sprite_160 (row): computes the phase of the frame counter 0C349F38 modulo 160 (rt_unsigned_mod; the
// original turns it into a float it never uses), draws the 70 x 6 backing sprite 17868 at (40, 8 * row) at 0.5 alpha
// and depth 0.82 * the layer scale, then the frame with sprites 20543/20548/20545, 20546/20547, 20542/20541/20544 at
// full alpha.
void match_draw_sprite_160(uint32_t row) {
    constexpr uint32_t kFrameCounter = 0x0C349F38, kBlinkPeriod = 160;
    constexpr uint32_t kBacking = 17868;
    constexpr uint32_t kAssets[8] = {20543, 20548, 20545, 20546, 20547, 20542, 20541, 20544};
    constexpr float kBackingX = 40.0f, kBackingWidth = 70.0f, kBackingHeight = 6.0f, kBackingAlpha = 0.5f;
    const float kBackingDepth = 0x1.a3d70ap-1f;  // 0.82 (0x3F51EB85)
    const GuestFrame frame(kFrameBytes);
    // The division still leaves SR's M/Q bits as the original's call does.
    static_cast<void>(game_umod(load<uint32_t>(kFrameCounter), kBlinkPeriod));
    draw(kBacking, kBackingX, unsigned_to_float(row) * kRowHeight, kBackingWidth, kBackingHeight, kBackingDepth,
         kBackingAlpha);
    draw_frame(row, frame[0], frame[8], frame[4], kAssets, kOne);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C11A82C, match_draw_sprite_scaled, game::hud::match_draw_sprite_scaled)
VS2_GAME_FUNCTION(0x0C11A624, match_draw_sprite_160, game::hud::match_draw_sprite_160)
