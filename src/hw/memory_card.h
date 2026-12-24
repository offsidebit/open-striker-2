// The memory card: 256 blocks of 512 bytes kept in a file, and the presses that answer the game's boot-time card
// screens. The game reaches it through src/game/input/device_bus.cpp.
#pragma once
#include <cstdint>

namespace vs2 {

constexpr uint32_t kCardBlocks = 256, kCardBlockBytes = 512, kCardPhaseBytes = 128, kCardMediaInfoBytes = 24;

// The card's layout: which blocks hold the root, the allocation table, the directory and the files.
void card_media_info(uint8_t* out);
// Copies block `block` to `out`; false when there is no such block.
bool card_read_block(uint32_t block, uint8_t* out);
// Writes part of a block: a block is written in phases of 128 bytes. Nothing happens for a block that does not exist.
void card_write(uint32_t block, uint32_t phase, const uint8_t* data, uint32_t bytes);
// Saves the card to its file when it changed.
void vmu_flush();

}  // namespace vs2
