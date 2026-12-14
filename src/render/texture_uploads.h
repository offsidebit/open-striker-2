// Textures decoded when the game loads them (kmLoadTexture), not when a polygon first uses them: the store keeps,
// per texture, the decoded rows and the texels as they were handed over, keyed by the polygon words that name the
// texture (texture control word and size bits). Every load the game makes goes through texture_upload, and a load
// over a stored texture's texture memory replaces it, so a stored texture is what texture memory holds: the renderer
// takes it without reading texture memory, and decodes texture memory (texture_cache.cpp) only for a texture the
// store does not have. VS2_CHECK_TEXTURES=1 checks that against texture memory as the game runs.
#pragma once
#include <cstdint>
#include <vector>

namespace vs2::render {

// A run of texels the game loads: `bytes` from `texels` (host copy of guest memory) to texture memory at
// `vramOffset` (64-bit area).
struct TexelRun {
    uint32_t vramOffset;
    const uint8_t* texels;
    uint32_t bytes;
};

// The game loads the runs `runs[0..count)` as the texture that polygons will name with `tcw` and `sizeBits`. Decodes
// it now (a palettised texture to its palette indices: the palette is applied when it is drawn). Stored textures the
// runs overlap are dropped. Textures the store does not take (stride, format 7, a layout that reads texture memory
// outside the runs) are left to texture memory.
void texture_upload(uint32_t tcw, uint32_t sizeBits, const TexelRun* runs, int count);

// The game moves `bytes` of texture memory from `source` to `destination` (offsets in the 64-bit area; the texture
// allocator compacting a bank) and points the textures there at their new place: stored textures wholly inside the
// moved range move with it (their key's texture memory address too), the others it overlaps are dropped.
void texture_memory_moved(uint32_t destination, uint32_t source, uint32_t bytes);

// The renderer's copy of a stored texture (a GL texture name and what it was made from), one per palette selection
// of a palettised texture; the store only hands them to the release function set with texture_store_set_release
// when the texture is dropped.
struct GpuTexture {
    uint32_t control = 0;      // the texture control word it was made for (its palette selection)
    uint32_t id = 0;
    int w = 0, h = 0;          // its storage size (a texture pack may replace the decoded size)
    uint32_t paletteHash = 0;  // palettised: the palette it was made with
    uint64_t paletteEpoch = 0; // ... checked again when palette or texture memory writes moved g_texEpoch
    uint64_t upscalePending = 0;  // --tex-upscale: the upscaled texture being made (texture_upscale.h)
};

struct StoredTexture {
    std::vector<uint32_t> rows;   // decoded: RGBA, or for a palettised texture the palette index of every texel
    int w = 0, h = 0;
    bool palettised = false;
    std::vector<GpuTexture> gpu;
};

// The stored texture that polygons name with (`tcw`, `sizeBits`), or null.
StoredTexture* texture_stored(uint32_t tcw, uint32_t sizeBits);

// Called with each GpuTexture of a dropped texture.
void texture_store_set_release(void (*release)(GpuTexture&));

// The RGBA rows of `texture` for the palette selection of `tcw`, `palette(i)` giving palette entry i as RGBA.
void texture_rgba(const StoredTexture& texture, uint32_t tcw, uint32_t (*palette)(uint32_t),
                  std::vector<uint32_t>& out);

// VS2_TEX_STATS=1 at exit: loads stored and not taken, lookups served and missed; with VS2_CHECK_TEXTURES=1 also the
// lookups whose texture memory no longer held the stored texels (not_matching) and the textures made from the store
// that were also decoded from texture memory and compared (checked / mismatched).
struct TextureUploadStats {
    uint64_t stored = 0, rejected = 0, served = 0, missed = 0, notMatching = 0, checked = 0, mismatched = 0;
    uint64_t moves = 0, moved = 0;     // texture memory moves, stored textures they moved
    uint64_t missedByFormat[8] = {};   // pixel format of the textures looked up and not found
};
TextureUploadStats& texture_upload_stats();

// VS2_CHECK_TEXTURES=1.
bool texture_check_enabled();

}  // namespace vs2::render
