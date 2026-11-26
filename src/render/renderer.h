// The native OpenGL 3.3 renderer (gl_renderer.cpp): draws render::Frame into an offscreen framebuffer that the
// frontend presents and screenshots.
#pragma once
#include <cstdint>
#include <vector>

#include "frame.h"
#include "gl.h"

namespace vs2 {
// Frontend options, set before render::init().
extern int g_renderW, g_renderH;   // framebuffer size (--scale)
extern int g_msaa;                 // multisample count; 1 = off
extern bool g_aniso;               // mipmaps + anisotropic filtering on filtered textures
extern bool g_widescreen;          // --widescreen: the frame is wider than the game's 640-unit screen
extern float g_wideVisW;           // visible width in game units under --widescreen (853.3 for 16:9)
}  // namespace vs2

namespace vs2::render {

void init();
GLuint framebuffer();   // the resolved (single-sampled) colour target
void read_pixels(std::vector<uint8_t>& rgb, int& width, int& height);

// Draws `frame`: clears to the clear colour, then the opaque pass, the shadow volumes, the punch-through and the
// translucent passes. The frame's vertex list is used as the vertex buffer and is left as it was.
void draw_frame(Frame& frame);

// Resizes the render target (fullscreen at the desktop resolution, or --native-res).
void render_resize(int w, int h);

// Development switch (VS2_DRAW_ONLY_SHOTS): skip the GL work on frames that are
// not captured. The scene is still decoded and hashed, so game behaviour and
// the frame hashes are unaffected; only rasterisation is skipped.
extern bool g_drawEnabled;

// Diagnostics.
extern uint64_t g_drawnFrames;
extern uint32_t g_lastTriangles;

// Supplied by the texture cache: the GL texture for a material's texture.
GLuint texture_for(const TextureKey& key);

}  // namespace vs2::render
