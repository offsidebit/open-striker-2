// PVR2 renderer: draws the frame's display list (display_list.h) with
// OpenGL 3.3 - shaders, framebuffers, sampler objects, the batch loop.
#include <chrono>
#include <algorithm>
#include <string>
#include <cmath>
#include <cstring>
#include <vector>
#include "dc.h"
#include "registers.h"
#include "gl.h"
#include "ta.h"
#include "display_list.h"
#include "texture_cache.h"

using namespace vs2gl;

namespace vs2 {

// Enhancements over the original hardware (configurable from the frontend).
int g_msaa = 4;            // multisample anti-aliasing (the PVR2 had none)
bool g_aniso = true;       // mipmaps + anisotropic filtering on filtered textures

// ---------------------------------------------------------------------------
// GL objects
static GLuint g_prog = 0, g_vao = 0, g_vbo = 0, g_fbo = 0, g_fbTex = 0, g_fbDepth = 0;
// Multisampled render target (when g_msaa > 1), resolved into g_fbo.
static GLuint g_msFbo = 0, g_msColor = 0, g_msDepth = 0;
static GLuint draw_fbo() { return g_msFbo ? g_msFbo : g_fbo; }
static GLint u_xoff, u_2dfix;
static GLint u_fogTab, u_fogMode, u_fogDensity, u_fogColRam, u_fogColVert;
static GLuint g_fogTex = 0;
static GLint u_tex, u_texEnable, u_shad, u_useAlpha, u_ignTexA, u_offset, u_alphaTest, u_alphaRef, u_scale;
int g_renderW = 640 * 2, g_renderH = 480 * 2;   // overridden by --scale

static const char* kVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aBase;
layout(location=3) in vec4 aOffs;
layout(location=4) in float aOverlay;
uniform vec2 uScale;
uniform float uXOff;
uniform vec2 u2DFix;
out vec2 vUV;
out vec4 vBase;
out vec4 vOffs;
noperspective out float vZ;
void main(){
  float w = 1.0 / max(aPos.z, 1e-9);
  // full-screen 2D layer under --widescreen: stretch 0..640 across the frame
  float x = aOverlay > 0.5 ? 320.0 + (aPos.x - 320.0) / u2DFix.y : aPos.x;
  vec2 ndc = vec2((x + uXOff) * uScale.x - 1.0, 1.0 - aPos.y * uScale.y);
  gl_Position = vec4(ndc * w, 0.0, w);
  vUV = aUV;
  vBase = aBase;
  vOffs = aOffs;
  vZ = aPos.z;
})";
static const char* kFS = R"(#version 330 core
in vec2 vUV;
in vec4 vBase;
in vec4 vOffs;
noperspective in float vZ;
uniform sampler2D uTex;
uniform int uTexEnable, uShad, uUseAlpha, uIgnTexA, uOffset, uAlphaTest;
uniform float uAlphaRef;
uniform sampler2D uFogTab;
uniform int uFogMode;
uniform float uFogDensity;
uniform vec3 uFogColRam, uFogColVert;
float fog_table(float invw) {
  float z = clamp(invw * uFogDensity, 1.0, 255.9999);
  float e = floor(log2(z));
  float m = z * 16.0 / exp2(e) - 16.0;
  float idx = floor(m) + e * 16.0;
  vec2 ent = texelFetch(uFogTab, ivec2(int(idx), 0), 0).rg;   // r = entry hi byte, g = lo byte
  return mix(ent.r, ent.g, fract(m));
}
out vec4 oColor;
void main(){
  vec4 base = vBase;
  if (uUseAlpha == 0) base.a = 1.0;
  vec4 c = base;
  if (uTexEnable != 0) {
    vec4 t = texture(uTex, vUV);
    if (uIgnTexA != 0) t.a = 1.0;
    if (uShad == 0) c = t;
    else if (uShad == 1) c = vec4(t.rgb * base.rgb, t.a);
    else if (uShad == 2) c = vec4(mix(base.rgb, t.rgb, t.a), base.a);
    else c = t * base;
    if (uOffset != 0) c.rgb += vOffs.rgb;
  }
  if (uAlphaTest != 0 && c.a < uAlphaRef) discard;
  if (uFogMode == 0) {
      float f = fog_table(vZ);
      c.rgb = mix(c.rgb, uFogColRam, f);
  }
  else if (uFogMode == 1) { c.rgb = mix(c.rgb, uFogColVert, vOffs.a); }
  else if (uFogMode == 3) { c = vec4(uFogColRam, fog_table(vZ)); }
  oColor = clamp(c, 0.0, 1.0);
  gl_FragDepth = clamp(log2(max(vZ, 1e-12)) / 80.0 + 0.5, 0.0, 1.0);
})";

static GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "shader: %s\n", log);
    }
    return s;
}

static void init_samplers();
void renderer_init() {
    g_prog = glCreateProgram();
    glAttachShader(g_prog, compile(GL_VERTEX_SHADER, kVS));
    glAttachShader(g_prog, compile(GL_FRAGMENT_SHADER, kFS));
    glLinkProgram(g_prog);
    GLint ok;
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(g_prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "link: %s\n", log);
    }
    u_tex = glGetUniformLocation(g_prog, "uTex");
    u_texEnable = glGetUniformLocation(g_prog, "uTexEnable");
    u_shad = glGetUniformLocation(g_prog, "uShad");
    u_useAlpha = glGetUniformLocation(g_prog, "uUseAlpha");
    u_ignTexA = glGetUniformLocation(g_prog, "uIgnTexA");
    u_offset = glGetUniformLocation(g_prog, "uOffset");
    u_alphaTest = glGetUniformLocation(g_prog, "uAlphaTest");
    u_alphaRef = glGetUniformLocation(g_prog, "uAlphaRef");
    u_scale = glGetUniformLocation(g_prog, "uScale");
    u_xoff = glGetUniformLocation(g_prog, "uXOff");
    u_2dfix = glGetUniformLocation(g_prog, "u2DFix");
    u_fogTab = glGetUniformLocation(g_prog, "uFogTab");
    u_fogMode = glGetUniformLocation(g_prog, "uFogMode");
    u_fogDensity = glGetUniformLocation(g_prog, "uFogDensity");
    u_fogColRam = glGetUniformLocation(g_prog, "uFogColRam");
    u_fogColVert = glGetUniformLocation(g_prog, "uFogColVert");
    glGenTextures(1, &g_fogTex);
    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)12);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (void*)20);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (void*)24);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(GVert), (void*)28);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(i);
    glGenFramebuffers(1, &g_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glGenTextures(1, &g_fbTex);
    glBindTexture(GL_TEXTURE_2D, g_fbTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_renderW, g_renderH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_fbTex, 0);
    glGenRenderbuffers(1, &g_fbDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, g_fbDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, g_renderW, g_renderH);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_fbDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) std::fprintf(stderr, "FBO incomplete\n");
    if (g_msaa > 1) {   // multisampled target, resolved into g_fbo after each frame
        GLint maxS = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxS);
        const int samples = std::min(g_msaa, (int)maxS);
        glGenFramebuffers(1, &g_msFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, g_msFbo);
        glGenRenderbuffers(1, &g_msColor);
        glBindRenderbuffer(GL_RENDERBUFFER, g_msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, g_renderW, g_renderH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_msColor);
        glGenRenderbuffers(1, &g_msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, g_msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, g_renderW, g_renderH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_msDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "MSAA FBO incomplete, disabled\n");
            g_msFbo = 0;
        } else
            LOGI("renderer: %dx%d, %dx MSAA on %s", g_renderW, g_renderH, samples,
                 (const char*)glGetString(GL_RENDERER));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    init_samplers();
}

GLuint renderer_fbo() { return g_fbo; }

static const GLenum kDepthFunc[8] = {GL_NEVER,   GL_LESS,     GL_EQUAL,  GL_LEQUAL,
                                     GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
static GLenum blend_factor(int instr, bool src) {
    switch (instr) {
        case 0: return GL_ZERO;
        case 1: return GL_ONE;
        case 2: return src ? GL_DST_COLOR : GL_SRC_COLOR;
        case 3: return src ? GL_ONE_MINUS_DST_COLOR : GL_ONE_MINUS_SRC_COLOR;
        case 4: return GL_SRC_ALPHA;
        case 5: return GL_ONE_MINUS_SRC_ALPHA;
        case 6: return GL_DST_ALPHA;
        default: return GL_ONE_MINUS_DST_ALPHA;
    }
}

// Texture sampling state as sampler objects: [filtered][wrap S][wrap T],
// wrap 0 = clamp, 1 = mirrored repeat, 2 = repeat (one bind per batch instead
// of re-specifying five texture parameters).
static GLuint g_samplers[2][3][3];
static void init_samplers() {
    static const GLenum wrap[3] = {GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, GL_REPEAT};
    for (int f = 0; f < 2; ++f)
        for (int s = 0; s < 3; ++s)
            for (int t = 0; t < 3; ++t) {
                GLuint& id = g_samplers[f][s][t];
                glGenSamplers(1, &id);
                glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER,
                                    f ? (g_aniso ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR) : GL_NEAREST);
                glSamplerParameterf(id, 0x84FE /*MAX_ANISOTROPY*/, (f && g_aniso) ? 16.0f : 1.0f);
                glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, f ? GL_LINEAR : GL_NEAREST);
                glSamplerParameteri(id, GL_TEXTURE_WRAP_S, wrap[s]);
                glSamplerParameteri(id, GL_TEXTURE_WRAP_T, wrap[t]);
            }
}

// Redundant-state filter for the batch loop (values start unknown).
struct GlState {
    GLenum depthFn = 0;
    int depthMk = -1, stencilMode = -1, blendOn = -1;
    GLenum bs = 0, bd = 0;
    int uni[7] = {-1, -1, -1, -1, -1, -1, -1};
    float aref = -1.0f;
    GLuint tex = 0, smp = 0;
    void depthFunc(GLenum f) {
        if (f != depthFn) {
            glDepthFunc(f);
            depthFn = f;
        }
    }
    void depthMask(GLboolean m) {
        if (m != depthMk) {
            glDepthMask(m);
            depthMk = m;
        }
    }
    void stencil(int mode) {   // 0: translucent (no writes), 1: receiver bit cleared, 2: receiver bit set
        if (mode == stencilMode) return;
        stencilMode = mode;
        if (mode) {
            glStencilMask(0x02);
            glStencilFunc(GL_ALWAYS, mode == 2 ? 0x02 : 0x00, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        } else {
            glStencilMask(0);
            glStencilFunc(GL_ALWAYS, 0, 0);
        }
    }
    void blend(GLenum s, GLenum d) {
        if (blendOn != 1) {
            glEnable(GL_BLEND);
            blendOn = 1;
        }
        if (s != bs || d != bd) {
            glBlendFunc(s, d);
            bs = s;
            bd = d;
        }
    }
    void noBlend() {
        if (blendOn != 0) {
            glDisable(GL_BLEND);
            blendOn = 0;
        }
    }
    void uniform(int slot, GLint loc, int v) {
        if (uni[slot] != v) {
            glUniform1i(loc, v);
            uni[slot] = v;
        }
    }
    void alphaRef(float v) {
        if (v != aref) {
            glUniform1f(u_alphaRef, v);
            aref = v;
        }
    }
    void texture(GLuint id) {
        if (id != tex) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, id);
            tex = id;
        }
    }
    void sampler(GLuint id) {
        if (id != smp) {
            glBindSampler(0, id);
            smp = id;
        }
    }
};

uint64_t g_renderedFrames = 0;
uint32_t g_lastDrawnTris = 0;

uint64_t g_renderUs = 0;   // diagnostics: host time spent converting + drawing frames
void pvr_start_render() {
    const auto rs0 = std::chrono::steady_clock::now();
    struct RenderTimer {
        std::chrono::steady_clock::time_point t;
        ~RenderTimer() {
            g_renderUs +=
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count();
        }
    } renderTimer{rs0};
    const uint32_t paramBase = pvr_reg(reg::kPvrParamBase);
    TaContext* ctx = ta_find_context(paramBase);
    if (!ctx) return;
    parse_ta(ctx->data);
    if (!(pvr_reg(reg::kPvrIspFeedConfig) & 1)) sort_translucent();   // ISP_FEED_CFG presort bit clear -> auto-sort

    glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo());
    glViewport(0, 0, g_renderW, g_renderH);
    // Background: use the colour of the background plane's first vertex.
    {
        const uint32_t tag = pvr_reg(reg::kPvrIspBackground);
        const uint32_t addr = (paramBase & 0xF00000) + ((tag >> 3) & 0x1FFFFF) * 4;
        const int skip = (tag >> 24) & 7;
        uint32_t isp;
        std::memcpy(&isp, g_vram + vram32_to_64(addr), 4);
        const bool tex = isp & (1u << 25), uv16 = isp & (1u << 22);
        uint32_t colAddr = addr + 12 + 12 + (tex ? (uv16 ? 4 : 8) : 0);
        uint32_t col;
        std::memcpy(&col, g_vram + vram32_to_64(colAddr), 4);
        (void)skip;
        uint8_t c[4];
        unpack_argb(col, c);
        glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, 1.f);
    }
    glClearDepth(0.0);
    glDepthMask(GL_TRUE);
    glClearStencil(0);
    glStencilMask(0xFF);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glUseProgram(g_prog);
    glUniform1i(u_tex, 0);
    {   // fog unit state
        uint8_t tab[128 * 4];
        for (int i = 0; i < 128; ++i) {
            const uint32_t e = pvr_reg(reg::kPvrFogTable + i * 4);
            tab[i * 4] = (e >> 8) & 0xFF;
            tab[i * 4 + 1] = e & 0xFF;
            tab[i * 4 + 2] = 0;
            tab[i * 4 + 3] = 255;
        }
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_fogTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 128, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, tab);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(u_fogTab, 1);
        const uint32_t dens = pvr_reg(reg::kPvrFogDensity);
        glUniform1f(u_fogDensity, (float)(((dens >> 8) & 0xFF) / 128.0 * std::ldexp(1.0, (int8_t)(dens & 0xFF))));
        const uint32_t cr = pvr_reg(reg::kPvrFogColorRam), cv = pvr_reg(reg::kPvrFogColorVertex);
        glUniform3f(u_fogColRam, ((cr >> 16) & 0xFF) / 255.f, ((cr >> 8) & 0xFF) / 255.f, (cr & 0xFF) / 255.f);
        glUniform3f(u_fogColVert, ((cv >> 16) & 0xFF) / 255.f, ((cv >> 8) & 0xFF) / 255.f, (cv & 0xFF) / 255.f);
    }
    // Widescreen: the visible window extends past the game's 640-wide screen on
    // both sides (geometry the game submits beyond x=0..640 becomes visible).
    const float visW = 480.0f * (float)g_renderW / (float)g_renderH;
    glUniform2f(u_scale, 2.0f / visW, 2.0f / 480.0f);
    glUniform1f(u_xoff, (visW - 640.0f) * 0.5f);
    if (g_widescreen)
        glUniform2f(u_2dfix, -(g_wideVisW - 640.0f) * 0.5f, 640.0f / g_wideVisW);
    else
        glUniform2f(u_2dfix, 0.0f, 1.0f);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);   // filled once below, after the extra geometry is appended
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    const float alphaRef = (pvr_reg(reg::kPvrPunchThroughRef) & 0xFF) / 255.0f;
    // Draw order: opaque, punch-through, translucent (submission order within each).
    const int order[3] = {0, 4, 2};
    uint32_t tris = 0;
    // append modifier-volume triangles and a full-screen quad to the vertex buffer
    const uint32_t modFirst = (uint32_t)g_verts.size();
    g_verts.insert(g_verts.end(), g_modTris.begin(), g_modTris.end());
    const uint32_t quadFirst = (uint32_t)g_verts.size();
    {
        GVert q[6] = {};
        const float xy[6][2] = {{-1000, -1000}, {2000, -1000}, {-1000, 2000},
                                {2000, -1000},  {2000, 2000},  {-1000, 2000}};
        for (int i = 0; i < 6; ++i) {
            q[i].x = xy[i][0];
            q[i].y = xy[i][1];
            q[i].z = 1.0f;
        }
        const uint32_t sc = pvr_reg(reg::kPvrShadowScale);
        const uint8_t shade = (sc & 0x100) ? (uint8_t)(sc & 0xFF) : 128;
        for (auto& v : q) {
            v.base[0] = v.base[1] = v.base[2] = shade;
            v.base[3] = 255;
        }
        g_verts.insert(g_verts.end(), q, q + 6);
    }
    glBufferData(GL_ARRAY_BUFFER, g_verts.size() * sizeof(GVert), g_verts.data(), GL_STREAM_DRAW);
    glEnable(GL_STENCIL_TEST);
    for (int li : order) {
        if (li == 2 && !g_modTris.empty()) {
            // 1) volumes toggle stencil bit 0 where a face lies in front of the scene
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_GREATER);
            glDisable(GL_BLEND);
            glUniform1i(u_texEnable, 0);
            glUniform1i(u_alphaTest, 0);
            glStencilMask(0x01);
            glStencilFunc(GL_ALWAYS, 0, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
            glDrawArrays(GL_TRIANGLES, (GLint)modFirst, (GLsizei)g_modTris.size());
            // 2) darken shadow receivers inside a volume (stencil == 3)
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDisable(GL_DEPTH_TEST);
            glStencilMask(0);
            glStencilFunc(GL_EQUAL, 3, 0x03);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ZERO, GL_SRC_COLOR);
            glUniform1i(u_useAlpha, 1);
            glUniform1i(u_offset, 0);
            glUniform1i(u_fogMode, 2);
            glDrawArrays(GL_TRIANGLES, (GLint)quadFirst, 6);
            glEnable(GL_DEPTH_TEST);
            glDisable(GL_BLEND);
        }
        GlState st;   // starts "unknown": the first batch sets everything
        for (const Batch& b : g_batches) {
            if (b.list != li || b.count == 0) continue;
            const bool tex = b.isp & (1u << 25);
            // GL state is only touched when it differs from the previous batch.
            st.depthFunc(kDepthFunc[(b.isp >> 29) & 7]);
            // Translucent polygons are sorted by the PVR, not depth-buffered against each other.
            st.depthMask((li == 2 || (b.isp & (1u << 26))) ? GL_FALSE : GL_TRUE);
            st.stencil(li != 2 ? (b.shadow ? 2 : 1) : 0);   // opaque/punch-through: stencil bit 1 = shadow receiver
            if (li == 2)
                st.blend(blend_factor((b.tsp >> 29) & 7, true), blend_factor((b.tsp >> 26) & 7, false));
            else
                st.noBlend();
            st.uniform(0, u_texEnable, tex ? 1 : 0);
            st.uniform(1, u_shad, (b.tsp >> 6) & 3);
            st.uniform(2, u_useAlpha, (b.tsp >> 20) & 1);
            st.uniform(3, u_ignTexA, (b.tsp >> 19) & 1);
            st.uniform(4, u_offset, (b.isp >> 24) & 1);
            st.uniform(5, u_alphaTest, li == 4 ? 1 : 0);
            st.uniform(6, u_fogMode, (int)((b.tsp >> 22) & 3));
            st.alphaRef(alphaRef);
            if (tex) {
                st.texture(get_texture(b.tcw, b.tsp));
                const int filt = ((b.tsp >> 13) & 3) != 0;
                const int clamp = (b.tsp >> 15) & 3, flip = (b.tsp >> 17) & 3;
                const int ws = (clamp & 2) ? 0 : (flip & 2) ? 1 : 2, wt = (clamp & 1) ? 0 : (flip & 1) ? 1 : 2;
                st.sampler(g_samplers[filt][ws][wt]);
            }
            glDrawArrays(GL_TRIANGLES, (GLint)b.first, (GLsizei)b.count);
            tris += b.count / 3;
        }
    }
    glBindSampler(0, 0);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    if (g_msFbo) {   // resolve MSAA
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_msFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
        glBlitFramebuffer(0, 0, g_renderW, g_renderH, 0, 0, g_renderW, g_renderH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_lastDrawnTris = tris;
    ++g_renderedFrames;
}

void renderer_read_pixels(std::vector<uint8_t>& rgb, int& w, int& h) {
    w = g_renderW;
    h = g_renderH;
    rgb.resize((size_t)w * h * 3);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

}  // namespace vs2
