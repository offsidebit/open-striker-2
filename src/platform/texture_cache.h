// The textures the game loaded (render/texture_uploads.h) as OpenGL textures, with texture packs (texture_cache.cpp).
#pragma once
#include <cstdint>
#include <string>

#include "gl.h"

namespace vs2 {

extern bool g_aniso;   // mipmaps + anisotropic filtering (frontend option)

// The GL texture for a polygon's texture control word and TSP word, made on first use, and again when the palette of a
// palettised one changed.
GLuint get_texture(uint32_t tcw, uint32_t tsp);
// --dump-textures / <data>/textures: replace textures by content hash.
void texture_pack_init(const std::string& pack, bool dump);

}  // namespace vs2
