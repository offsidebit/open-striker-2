#pragma once
#include <cstdint>

namespace vs2 {

// The consumer of the parameter stream: the frontend decodes each block into a native frame as it arrives
// (src/platform/ta_decoder.cpp); the headless build ignores it. A context is keyed by the parameter memory it
// stands for (ta_context_key of TA_ISP_BASE when lists start, of PARAM_BASE when it is rendered).
void ta_stream_open(uint32_t key);
void ta_stream_block(uint32_t key, const uint8_t* block);
inline uint32_t ta_context_key(uint32_t base) { return base & 0xF00000; }

// A sprite as the game computed it, handed to the decoder without going through the parameter bytes
// (src/game/gfx/sprite_draw.cpp). Its parameters are a polygon header block and a two-block sprite vertex.
struct TaSprite {
    uint32_t control, isp, tsp, texture;   // the polygon header's words
    uint32_t baseColour, offsetColour;     // packed ARGB
    float x[4], y[4], depth[3];            // corners A, B, C, D; D has no depth of its own
    uint32_t uv[3];                        // packed 16-bit u (high half) and v of corners A, B, C
};
constexpr uint32_t kTaSpriteBlocks = 3;    // 32 bytes of header and 64 of vertex
void ta_stream_native_sprite(uint32_t key, const TaSprite& sprite);
// The sprite goes to the TA FIFO now: it is applied at once and the three blocks that follow are not decoded again.
void ta_native_sprite_direct(const TaSprite& sprite);
// The sprite was written into a list in main RAM at `address`: it is applied when the list's DMA reaches it, if the
// RAM still holds the bytes that were written.
void ta_native_sprite_buffered(uint32_t address, const TaSprite& sprite);
// Called by the DMA before it sends the block at `address`.
void ta_dma_block(uint32_t address);

void ta_list_init(uint32_t ispBase, uint32_t olBase);
void ta_list_cont();
uint32_t ta_next_opb();
uint32_t holly_sb(uint32_t a);
uint32_t pvr_reg(uint32_t a);
uint32_t* pvr_regs();

}  // namespace vs2
