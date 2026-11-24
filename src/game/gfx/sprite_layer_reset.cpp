// Clearing every sprite layer's records (the reset sprite_layer_init continues into).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;
constexpr uint32_t kMemSetBytes = 0x0C03CE68;          // mem_set_bytes(destination, value, count)
constexpr uint32_t kLayerField0 = 0x0C12253A;          // sprite_layer_get_field0(layer): the layer record
constexpr uint32_t kLayerField4 = 0x0C12254C;          // sprite_layer_get_field4(layer): its sprite records
constexpr uint32_t kLayerSpriteCount = 0x0C122560;     // sprite_layer_get_count(layer)
constexpr uint32_t kLayerRecordBytes = 56, kSpriteRecordBytes = 92;
constexpr uint32_t kLayerState = 2;                    // int16 in the layer record
constexpr uint16_t kLayerStateCleared = 3;

}  // namespace

// For each layer: clears its sprite records - the original clears the first one once per sprite, never advancing
// (kept) - then its layer record, and sets the record's state halfword to 3. Counts are re-read every time round.
void gfx_clear_sprite_layer_slot() {
    const GuestFrame frame(32);   // saved r14, r13, r12, r11, r10, r9, r8 and pr
    store<uint32_t>(frame[28], g_cpu.r[14]);
    store<uint32_t>(frame[24], g_cpu.r[13]);
    store<uint32_t>(frame[20], g_cpu.r[12]);
    store<uint32_t>(frame[16], g_cpu.r[11]);
    store<uint32_t>(frame[12], g_cpu.r[10]);
    store<uint32_t>(frame[8], g_cpu.r[9]);
    store<uint32_t>(frame[4], g_cpu.r[8]);
    store<uint32_t>(frame[0], g_cpu.pr);
    for (int32_t layer = 0;;) {
        if (layer >= load<int32_t>(kSpriteLayerCount)) break;
        loop_back_edge(0x0C122590);
        const uint32_t sprites = call_game<uint32_t>(kLayerField4, layer);
        for (int32_t sprite = 0;;) {
            if (sprite >= call_game<int32_t>(kLayerSpriteCount, layer)) break;
            loop_back_edge(0x0C12259A);
            call_game(kMemSetBytes, sprites, 0u, kSpriteRecordBytes);
            ++sprite;
        }
        call_game(kMemSetBytes, call_game<uint32_t>(kLayerField0, layer), 0u, kLayerRecordBytes);
        store<uint16_t>(call_game<uint32_t>(kLayerField0, layer) + kLayerState, kLayerStateCleared);
        ++layer;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C122574, gfx_clear_sprite_layer_slot, game::gfx::gfx_clear_sprite_layer_slot)
