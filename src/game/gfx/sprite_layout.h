// The sprite layout table (0C1A2A98): one 6-byte entry per sprite frame, indexed by the frame number. Most drawers
// read byte +4 as the frame's width and +5 as its height, in grid cells; each reads them the way the original did
// (some add 1, some sign-extend), so the field reads stay with the drawers.
#pragma once
#include <cstdint>

namespace vs2::game {

constexpr uint32_t kSpriteLayouts = 0x0C1A2A98;
constexpr uint32_t kSpriteLayoutBytes = 6;

// Address of the layout entry of sprite frame `frame`.
constexpr uint32_t sprite_layout(uint32_t frame) { return kSpriteLayouts + kSpriteLayoutBytes * frame; }

}  // namespace vs2::game
