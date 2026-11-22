// Two small HUD labels drawn right to left from x = 576: one or two sprites chosen by a kind, each placed left of
// the previous by its width (layout byte +4) times 8, with a further 8 between two sprites. Kinds without a sprite
// of their own draw the sprite their caller left in r13 (the originals use that register without setting it).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;   // hud_draw_sprite_scaled(sprite, x, y, scale, value)
constexpr uint32_t kLayout = 0x0C1A2A98;             // 6 bytes per sprite frame, +4 the width
constexpr uint32_t kLayoutBytes = 6, kLayoutWidth = 4;
constexpr uint32_t kFrameMask = 0xBFFF;              // bit 14 of a sprite id is not part of its frame number
constexpr uint32_t kFrameBytes = 36;                 // r11..r13, fr12..fr15, pr and the saved y
constexpr float kRightEdge = 576.0f;
constexpr float kUnit = 8.0f;
constexpr float kScale = 0x1.04d55p-9f;              // 0.00199 as the game stores it (0x3B026AA8)
constexpr float kOpaque = 1.0f;

// The pen of a right-aligned row of sprites.
class RightAlignedRow {
public:
    explicit RightAlignedRow(float y) : y_(y) {}

    void draw(uint32_t sprite, float value) {
        const uint32_t width = load<uint8_t>(kLayout + kLayoutBytes * ((sprite & 0xFFFF) & kFrameMask) + kLayoutWidth);
        g_cpu.fpul = width;
        x_ = x_ - static_cast<float>(static_cast<int32_t>(width)) * kUnit;
        call_game(kDrawSpriteScaled, sprite, x_, y_, kScale, value);
    }
    void gap() { x_ = x_ - kUnit; }

private:
    float x_ = kRightEdge;
    float y_;
};

}  // namespace

// hud_draw_kind_sprite_21103(kind, y, value): kind 0 draws sprite 21104, kind 1 sprite 21103, kind 2 sprite 21037
// (opaque) then 21104, kind 3 sprite 21103 then 21038 (opaque); any other kind the caller's sprite.
void draw_kind_sprite_21103(int32_t kind, float y, float value) {
    // Read before anything else: for other kinds the original draws whatever sprite id its caller left in r13.
    const uint32_t entrySprite = g_cpu.r[13];
    const GuestFrame frame(kFrameBytes);
    RightAlignedRow row(y);
    switch (kind) {
        case 0: row.draw(21104, value); break;
        case 1: row.draw(21103, value); break;
        case 2:
            row.draw(21037, kOpaque);
            row.gap();
            row.draw(21104, value);
            break;
        case 3:
            row.draw(21103, value);
            row.gap();
            row.draw(21038, kOpaque);
            break;
        default: row.draw(entrySprite, value); break;
    }
}

// hud_draw_kind_sprite_21826(kind, y, value): kind 2 draws sprite 20021 (opaque) then 20093, kind 3 sprite 20092
// then 20022 (opaque); any other kind the caller's sprite.
void draw_kind_sprite_21826(int32_t kind, float y, float value) {
    // Read before anything else: for other kinds the original draws whatever sprite id its caller left in r13.
    const uint32_t entrySprite = g_cpu.r[13];
    const GuestFrame frame(kFrameBytes);
    RightAlignedRow row(y);
    switch (kind) {
        case 2:
            row.draw(20021, kOpaque);
            row.gap();
            row.draw(20093, value);
            break;
        case 3:
            row.draw(20092, value);
            row.gap();
            row.draw(20022, kOpaque);
            break;
        default: row.draw(entrySprite, value); break;
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10DFA8, hud_draw_kind_sprite_21103, game::hud::draw_kind_sprite_21103)
VS2_GAME_FUNCTION(0x0C10E06E, hud_draw_kind_sprite_21826, game::hud::draw_kind_sprite_21826)
