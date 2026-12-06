// The meter panel of a match screen: a header sprite centred by the byte 0C1A80CA, a column of six labels, one of two
// frames (upper or lower half of the screen) and four sprites along the top.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(asset, x, y, z, alpha)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

struct Corner {
    uint32_t asset;
    float x, y;
};
struct Edge {
    uint32_t asset;
    float x, y, width, height;
};
struct Frame {
    Corner corners[4];
    Edge edges[4];
};

// The frame for the upper half (first argument 0) and for the lower half.
constexpr Frame kFrames[2] = {
    {{{19966, 24.0f, 48.0f}, {19964, 24.0f, 240.0f}, {19967, 608.0f, 240.0f}, {19968, 608.0f, 64.0f}},
     {{19969, 24.0f, 72.0f, 1.0f, 21.0f},
      {19963, 32.0f, 240.0f, 72.0f, 1.0f},
      {19970, 608.0f, 72.0f, 1.0f, 21.0f},
      {19971, 112.0f, 64.0f, 62.0f, 1.0f}}},
    {{{19975, 24.0f, 248.0f}, {19973, 24.0f, 440.0f}, {19976, 608.0f, 440.0f}, {19977, 608.0f, 264.0f}},
     {{19978, 24.0f, 272.0f, 1.0f, 21.0f},
      {19972, 32.0f, 440.0f, 72.0f, 1.0f},
      {19979, 608.0f, 272.0f, 1.0f, 21.0f},
      {19980, 112.0f, 264.0f, 62.0f, 1.0f}}},
};

}  // namespace

// match_draw_meter_sprites (half, labels): `half` places the label column (y 72 + 200 * half) and picks the frame;
// `labels` non-zero takes the six label sprites from the s16 table 0x0C1A0690 instead of 0x0C1A0684.
void match_draw_meter_sprites(uint32_t half, uint32_t labels) {
    constexpr uint32_t kFrameBytes = 48;  // five registers, fr12..fr15, pr and two local words
    constexpr uint32_t kLocalHalf = 0, kLocalLabels = 4;
    constexpr uint32_t kHeaderWidth = 0x0C1A80CA;   // u8
    constexpr uint32_t kHeader = 20061;
    constexpr uint32_t kLabelsA = 0x0C1A0684, kLabelsB = 0x0C1A0690;
    constexpr int32_t kLabelCount = 6, kScreenColumns = 80;
    constexpr float kColumnWidth = 8.0f, kHeaderY = 24.0f;
    constexpr float kLabelX = 224.0f, kLabelSecondX = 392.0f, kLabelY = 72.0f, kHalfHeight = 200.0f;
    constexpr float kFirstGap = 48.0f, kGap = 32.0f;
    constexpr float kTopY = 32.0f, kOne = 1.0f;
    constexpr uint32_t kTopAssets[4] = {20113, 20114, 20111, 20115};
    constexpr float kTopX[4] = {472.0f, 496.0f, 536.0f, 560.0f};
    const float kDepth = 0x1.0385c4p-9f;       // 0.00198 (0x3B01C2E2)
    const float kFrameDepth = 0x1.023638p-9f;  // 0.00197 (0x3B011B1C)

    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kLocalHalf], half);
    store<uint32_t>(frame[kLocalLabels], labels);

    // Centred: (80 - width) / 2 columns of 8 (C's division, rounding towards zero).
    const int32_t columns = (kScreenColumns - static_cast<int32_t>(load<uint8_t>(kHeaderWidth))) / 2;
    call_game<void>(kDrawUnitSprite, kHeader, static_cast<float>(columns) * kColumnWidth, kHeaderY, kDepth);

    float x = kLabelX;
    float y = kHalfHeight * static_cast<float>(static_cast<int32_t>(load<uint32_t>(frame[kLocalHalf]))) + kLabelY;
    for (int32_t i = 0;;) {
        const uint32_t table = load<uint32_t>(frame[kLocalLabels]) != 0 ? kLabelsB : kLabelsA;
        const uint32_t asset = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * i)));
        call_game<void>(kDrawUnitSprite, asset, x, y, kDepth);
        if (i == 0) x = kLabelSecondX;
        else if (i == 1) y = y + kFirstGap;
        else y = y + kGap;
        if (++i >= kLabelCount) break;
        loop_back_edge(0x0C110B44);
    }

    const Frame& f = kFrames[load<uint32_t>(frame[kLocalHalf]) != 0 ? 1 : 0];
    for (const Corner& c : f.corners) call_game<void>(kDrawSpriteScaled, c.asset, c.x, c.y, kFrameDepth, kOne);
    for (const Edge& e : f.edges)
        call_game<void>(kDrawSpriteAlpha, e.asset, e.x, e.y, e.width, e.height, kFrameDepth, kOne);
    for (int i = 0; i < 4; ++i) call_game<void>(kDrawUnitSprite, kTopAssets[i], kTopX[i], kTopY, kDepth);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C110ADC, match_draw_meter_sprites, game::hud::match_draw_meter_sprites)
