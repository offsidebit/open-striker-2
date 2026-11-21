// The corners of a scaled, rotated 2D sprite (for gfx_draw_sprite).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Computes the four screen corners of the sprite `sprite` into xs[0..3] and ys[0..3]. The corners are the points
// (1,1), (3,1), (3,3), (1,3) of a grid whose anchor is chosen by the sprite's flag word (+52): bits 0..1 the anchor
// column, bits 2..3 the anchor row, both 1 when the four low bits are clear. Relative to the anchor, a corner
// (dx, dy) lands at
//     x = position.x + dx * (scaleX * cosine) + dy * (scaleY * sine)
//     y = position.y - dx * (scaleX * sine) + dy * (scaleY * cosine)
// with the sprite's position at +4/+8; gfx_draw_sprite passes its two scale factors and math_sin_u16 /
// math_cos_u16 of the sprite's angle (+40). A zero offset skips its terms altogether, which keeps the
// position's bits when a product would be infinite or NaN.
void sprite_quad_corners(uint32_t sprite, uint32_t xs, uint32_t ys, float scaleX, float scaleY, float sine,
                         float cosine) {
    constexpr uint32_t kCornerGrid = 0x0C12A260;   // four (x, y) float pairs: (1,1) (3,1) (3,3) (1,3)
    constexpr uint32_t kPositionX = 4, kPositionY = 8, kFlags = 52;
    constexpr uint32_t kAnchorBits = 0xF, kAnchorMask = 3, kAnchorRowShift = 2;
    constexpr float kDefaultAnchor = 1.0f;
    constexpr int kCorners = 4;

    const float xByX = scaleX * cosine, xByY = scaleY * sine;
    const float yByX = scaleX * sine, yByY = scaleY * cosine;

    // The original copies the grid to a local first.
    float grid[2 * kCorners];
    for (int i = 0; i < 2 * kCorners; ++i) grid[i] = load<float>(kCornerGrid + 4 * static_cast<uint32_t>(i));

    float anchorX = kDefaultAnchor, anchorY = kDefaultAnchor;
    if ((load<uint32_t>(sprite + kFlags) & kAnchorBits) != 0) {
        anchorX = static_cast<float>(static_cast<int32_t>(load<uint32_t>(sprite + kFlags) & kAnchorMask));
        const int32_t flags = load<int32_t>(sprite + kFlags);
        anchorY = static_cast<float>((flags >> kAnchorRowShift) & static_cast<int32_t>(kAnchorMask));
    }

    for (int corner = 0; corner < kCorners; ++corner) {
        const float dx = grid[2 * corner] - anchorX;
        const float dy = grid[2 * corner + 1] - anchorY;
        // The position is read again for every corner: the outputs may lie in the sprite record.
        float x = load<float>(sprite + kPositionX);
        float y = load<float>(sprite + kPositionY);
        if (!(dx == 0.0f)) {
            x = dx * xByX + x;
            y = y + -(yByX * dx);
        }
        if (!(dy == 0.0f)) {
            x = dy * xByY + x;
            y = dy * yByY + y;
        }
        store<float>(xs + 4 * static_cast<uint32_t>(corner), x);
        store<float>(ys + 4 * static_cast<uint32_t>(corner), y);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D004, gfx_sprite_quad_corners, game::gfx::sprite_quad_corners)
