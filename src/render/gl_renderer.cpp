// The native renderer: draws a render::Frame with OpenGL 3.3 - shaders, framebuffers, sampler objects and the
// draw loop. It knows the frame only through frame.h: materials, vertices, shadow volumes and frame settings.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "gpu_models.h"
#include "quality.h"
#include "renderer.h"

using namespace vs2gl;

namespace vs2 {
extern int g_logLevel;   // 0 quiet, 1 info

// Enhancements over the original hardware (configurable from the frontend).
int g_msaa = 4;            // multisample anti-aliasing (the PVR2 had none)
bool g_aniso = true;       // mipmaps + anisotropic filtering on filtered textures

int g_renderW = 640 * 2, g_renderH = 480 * 2;   // overridden by --scale
}  // namespace vs2

namespace vs2::render {

bool g_drawEnabled = true;   // VS2_DRAW_ONLY_SHOTS: see renderer.h

// ---------------------------------------------------------------------------
// GL objects
static GLuint g_prog = 0, g_vao = 0, g_vbo = 0, g_ibo = 0, g_fbo = 0, g_fbTex = 0, g_fbDepth = 0;
// Multisampled render target (when g_msaa > 1), resolved into g_fbo.
static GLuint g_msFbo = 0, g_msColor = 0, g_msDepth = 0;
static int g_msSamples = 1;   // kept so render_resize can re-specify the MSAA storage
// Where polygons are drawn: the multisampled target, else the supersampled one (--ssaa), else the frame itself.
static GLuint draw_fbo() { return g_msFbo ? g_msFbo : supersample_framebuffer() ? supersample_framebuffer() : g_fbo; }
// The size polygons are drawn at: the render size, times the supersampling factor.
static int draw_w() { return g_renderW * g_ssaa; }
static int draw_h() { return g_renderH * g_ssaa; }
static GLint u_xoff, u_2dfix;
static GLint u_fogTab, u_fogMode, u_fogDensity, u_fogColRam, u_fogColVert;
static GLuint g_fogTex = 0;
static GLint u_tex, u_texEnable, u_shad, u_useAlpha, u_ignTexA, u_offset, u_alphaTest, u_alphaRef, u_scale;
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
#ifdef LINEAR_DEPTH
  gl_Position = vec4(ndc * w, 1.0 / 65536.0, w);   // depth = 1/w / 65536, exactly linear on the screen
#else
  gl_Position = vec4(ndc * w, 0.0, w);
#endif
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
#ifdef ALPHA_COVERAGE
  // uAlphaTest 2 (--alpha-coverage): the alpha, sharpened to a one-pixel ramp around the reference, is the coverage.
  float coverage = -1.0;
  if (uAlphaTest == 2) {
    coverage = clamp((c.a - uAlphaRef) / max(fwidth(c.a), 1e-4) + 0.5, 0.0, 1.0);
    if (coverage <= 0.0) discard;
  } else
#endif
  if (uAlphaTest != 0 && c.a < uAlphaRef) discard;
  if (uFogMode == 0) {
      float f = fog_table(vZ);
      c.rgb = mix(c.rgb, uFogColRam, f);
  }
  else if (uFogMode == 1) { c.rgb = mix(c.rgb, uFogColVert, vOffs.a); }
  else if (uFogMode == 3) { c = vec4(uFogColRam, fog_table(vZ)); }
  oColor = clamp(c, 0.0, 1.0);
#ifdef ALPHA_COVERAGE
  if (coverage >= 0.0) oColor.a = coverage;
#endif
#ifndef LINEAR_DEPTH
  gl_FragDepth = clamp(log2(max(vZ, 1e-12)) / 80.0 + 0.5, 0.0, 1.0);
#endif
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

bool g_linearDepth = false;
GLenum g_depthFormat = GL_DEPTH24_STENCIL8;

static void init_samplers();
void init() {
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (glClipControl && major * 10 + minor >= 45 && !getenv("VS2_SHADER_DEPTH")) {
        g_linearDepth = true;
        g_depthFormat = GL_DEPTH32F_STENCIL8;
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
        glEnable(GL_DEPTH_CLAMP);   // nothing is cut off at the depth range's ends
    }
    const auto with_defines = [](const char* source) {
        std::string s = source;
        const size_t at = s.find('\n') + 1;   // after #version
        if (g_linearDepth) s.insert(at, "#define LINEAR_DEPTH\n");
        if (g_alphaToCoverage) s.insert(at, "#define ALPHA_COVERAGE\n");   // --alpha-coverage
        return s;
    };
    g_prog = glCreateProgram();
    glAttachShader(g_prog, compile(GL_VERTEX_SHADER, with_defines(kVS).c_str()));
    glAttachShader(g_prog, compile(GL_FRAGMENT_SHADER, with_defines(kFS).c_str()));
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
    glGenTextures(1, &g_fogTex);   // the 128-entry fog table, re-uploaded only when it changes (apply_setup)
    glBindTexture(GL_TEXTURE_2D, g_fogTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 128, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glGenBuffers(1, &g_ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_ibo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)12);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), (void*)20);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), (void*)24);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)28);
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
    glRenderbufferStorage(GL_RENDERBUFFER, g_depthFormat, g_renderW, g_renderH);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_fbDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) std::fprintf(stderr, "FBO incomplete\n");
    if (g_msaa > 1) {   // multisampled target, resolved into g_fbo after each frame
        GLint maxS = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxS);
        const int samples = std::min(g_msaa, (int)maxS);
        g_msSamples = samples;
        glGenFramebuffers(1, &g_msFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, g_msFbo);
        glGenRenderbuffers(1, &g_msColor);
        glBindRenderbuffer(GL_RENDERBUFFER, g_msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, draw_w(), draw_h());
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_msColor);
        glGenRenderbuffers(1, &g_msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, g_msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, g_depthFormat, draw_w(), draw_h());
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_msDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "MSAA FBO incomplete, disabled\n");
            g_msFbo = 0;
        } else if (g_logLevel >= 1)
            std::fprintf(stderr, "renderer: %dx%d, %dx MSAA on %s\n", g_renderW, g_renderH, samples,
                         (const char*)glGetString(GL_RENDERER));
    }
    supersample_init(draw_w(), draw_h());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    init_samplers();
}

GLuint framebuffer() { return g_fbo; }

// Re-specifies the storage of the existing targets: used when the window grows
// (fullscreen on a large display), so the game is not rendered small and then
// stretched over the whole screen.
void render_resize(int w, int h) {
    if (w < 64 || h < 64 || (w == g_renderW && h == g_renderH)) return;
    g_renderW = w;
    g_renderH = h;
    glBindTexture(GL_TEXTURE_2D, g_fbTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindRenderbuffer(GL_RENDERBUFFER, g_fbDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, g_depthFormat, w, h);
    if (g_msFbo) {
        glBindRenderbuffer(GL_RENDERBUFFER, g_msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_msSamples, GL_RGBA8, draw_w(), draw_h());
        glBindRenderbuffer(GL_RENDERBUFFER, g_msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_msSamples, g_depthFormat, draw_w(), draw_h());
    }
    supersample_resize(draw_w(), draw_h());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static GLenum gl_compare(Compare c) {
    static const GLenum kCompare[8] = {GL_NEVER,   GL_LESS,     GL_EQUAL,  GL_LEQUAL,
                                       GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
    return kCompare[static_cast<int>(c)];
}
static GLenum gl_blend(BlendFactor f, bool source) {
    switch (f) {
        case BlendFactor::Zero: return GL_ZERO;
        case BlendFactor::One: return GL_ONE;
        case BlendFactor::OtherColour: return source ? GL_DST_COLOR : GL_SRC_COLOR;
        case BlendFactor::OneMinusOtherColour: return source ? GL_ONE_MINUS_DST_COLOR : GL_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SourceAlpha: return GL_SRC_ALPHA;
        case BlendFactor::OneMinusSourceAlpha: return GL_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DestinationAlpha: return GL_DST_ALPHA;
        case BlendFactor::OneMinusDestinationAlpha: return GL_ONE_MINUS_DST_ALPHA;
    }
    return GL_ONE;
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

uint64_t g_drawnFrames = 0;
double g_gpuMs = 0;
uint32_t g_lastTriangles = 0;

namespace {

// The per-frame uniforms and fog table.
void apply_setup(const FrameSetup& setup) {
    glClearColor(setup.clearColour[0] / 255.f, setup.clearColour[1] / 255.f, setup.clearColour[2] / 255.f, 1.f);
    glClearDepth(0.0);
    glDepthMask(GL_TRUE);
    glClearStencil(0);
    glStencilMask(0xFF);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glUseProgram(g_prog);
    glUniform1i(u_tex, 0);
    uint8_t table[128 * 4];
    for (int i = 0; i < 128; ++i) {
        table[i * 4] = setup.fogTable[i][0];
        table[i * 4 + 1] = setup.fogTable[i][1];
        table[i * 4 + 2] = 0;
        table[i * 4 + 3] = 255;
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_fogTex);
    static uint8_t uploaded[sizeof table];
    static bool haveUploaded = false;
    if (!haveUploaded || std::memcmp(uploaded, table, sizeof table) != 0) {   // the game rarely changes its fog
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 128, 1, GL_RGBA, GL_UNSIGNED_BYTE, table);
        std::memcpy(uploaded, table, sizeof table);
        haveUploaded = true;
    }
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(u_fogTab, 1);
    glUniform1f(u_fogDensity, setup.fogDensity);
    glUniform3f(u_fogColRam, setup.fogColourTable[0], setup.fogColourTable[1], setup.fogColourTable[2]);
    glUniform3f(u_fogColVert, setup.fogColourVertex[0], setup.fogColourVertex[1], setup.fogColourVertex[2]);
    // Widescreen: the visible window extends past the game's 640-wide screen on both sides (geometry beyond
    // x = 0..640 becomes visible).
    const float visibleWidth = 480.0f * (float)g_renderW / (float)g_renderH;
    glUniform2f(u_scale, 2.0f / visibleWidth, 2.0f / 480.0f);
    glUniform1f(u_xoff, (visibleWidth - 640.0f) * 0.5f);
    if (g_widescreen)
        glUniform2f(u_2dfix, -(g_wideVisW - 640.0f) * 0.5f, 640.0f / g_wideVisW);
    else
        glUniform2f(u_2dfix, 0.0f, 1.0f);
}

// Shadow volumes: toggle stencil bit 0 where a volume face lies in front of the scene, then darken the shadow
// receivers (stencil bit 1) that ended up inside a volume.
void draw_shadows(GLint volumesFirst, GLsizei volumeVertices, GLint quadFirst) {
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_GREATER);
    glDisable(GL_BLEND);
    glUniform1i(u_texEnable, 0);
    glUniform1i(u_alphaTest, 0);
    glStencilMask(0x01);
    glStencilFunc(GL_ALWAYS, 0, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
    glDrawArrays(GL_TRIANGLES, volumesFirst, volumeVertices);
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
    glDrawArrays(GL_TRIANGLES, quadFirst, 6);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
}

// GL sampler wrap index: 0 clamp, 1 mirrored repeat, 2 repeat.
int sampler_wrap(Wrap w) { return w == Wrap::Clamp ? 0 : w == Wrap::Mirror ? 1 : 2; }

// VS2_GPU_TIME: a timer query around each frame, read a few frames later so that nothing waits for it.
class GpuTimer {
public:
    void begin() {
        if (!enabled_) return;
        if (ids_[0] == 0) glGenQueries(kQueries, ids_);
        const int slot = static_cast<int>(frame_ % kQueries);
        if (frame_ >= kQueries) {
            GLuint64 ns = 0;
            glGetQueryObjectui64v(ids_[slot], GL_QUERY_RESULT, &ns);
            g_gpuMs += static_cast<double>(ns) / 1e6;
        }
        glBeginQuery(GL_TIME_ELAPSED, ids_[slot]);
    }
    void end() {
        if (!enabled_) return;
        glEndQuery(GL_TIME_ELAPSED);
        ++frame_;
    }

private:
    static constexpr int kQueries = 8;
    const bool enabled_ = getenv("VS2_GPU_TIME") && glGenQueries;
    GLuint ids_[kQueries] = {};
    uint64_t frame_ = 0;
};

}  // namespace

void draw_frame(Frame& frame) {
    static GpuTimer timer;
    timer.begin();
    glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo());
    glViewport(0, 0, draw_w(), draw_h());
    apply_setup(frame.setup);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    // One vertex buffer for the frame: the draws' vertices, then the shadow volumes, then a full-screen quad in
    // the shadow shade (removed again before returning).
    const size_t ownVertices = frame.vertices.size();
    const uint32_t volumesFirst = (uint32_t)frame.vertices.size();
    frame.vertices.insert(frame.vertices.end(), frame.shadowVolumes.begin(), frame.shadowVolumes.end());
    const uint32_t quadFirst = (uint32_t)frame.vertices.size();
    {
        Vertex quad[6] = {};
        const float corners[6][2] = {{-1000, -1000}, {2000, -1000}, {-1000, 2000},
                                     {2000, -1000},  {2000, 2000},  {-1000, 2000}};
        for (int i = 0; i < 6; ++i) {
            quad[i].x = corners[i][0];
            quad[i].y = corners[i][1];
            quad[i].z = 1.0f;
            quad[i].base[0] = quad[i].base[1] = quad[i].base[2] = frame.setup.shadowShade;
            quad[i].base[3] = 255;
        }
        frame.vertices.insert(frame.vertices.end(), quad, quad + 6);
    }
    glBufferData(GL_ARRAY_BUFFER, frame.vertices.size() * sizeof(Vertex), frame.vertices.data(), GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, frame.indices.size() * sizeof(uint32_t), frame.indices.data(),
                 GL_STREAM_DRAW);   // bound with the vertex array
    glEnable(GL_STENCIL_TEST);

    if (!frame.gpuDraws.empty()) gpu_models_begin_frame(frame);   // --gpu-transform
    uint32_t triangles = 0;
    for (const Pass pass : {Pass::Opaque, Pass::PunchThrough, Pass::Translucent}) {
        if (pass == Pass::Translucent && !frame.shadowVolumes.empty())
            draw_shadows((GLint)volumesFirst, (GLsizei)frame.shadowVolumes.size(), (GLint)quadFirst);
        const bool translucent = pass == Pass::Translucent;
        // --alpha-coverage: punch-through edges become MSAA coverage instead of a hard alpha test.
        const bool alphaCoverage = pass == Pass::PunchThrough && g_alphaToCoverage && g_msFbo;
        if (alphaCoverage) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        GlState st;   // starts "unknown": the first draw sets everything
        for (size_t di = 0; di < frame.draws.size(); ++di) {
            const Draw& draw = frame.draws[di];
            if (draw.pass != pass || (draw.count == 0 && draw.gpu < 0)) continue;
            const Material& m = draw.material;
            // GL state is only touched when it differs from the previous draw.
            st.depthFunc(gl_compare(m.depthCompare));
            // The translucent pass is sorted, not depth-buffered against itself.
            st.depthMask((translucent || !m.depthWrite) ? GL_FALSE : GL_TRUE);
            st.stencil(translucent ? 0 : (m.shadowReceiver ? 2 : 1));   // stencil bit 1 = shadow receiver
            if (translucent)
                st.blend(gl_blend(m.source, true), gl_blend(m.destination, false));
            else
                st.noBlend();
            st.uniform(0, u_texEnable, m.textured ? 1 : 0);
            st.uniform(1, u_shad, static_cast<int>(m.shading));
            st.uniform(2, u_useAlpha, m.useVertexAlpha ? 1 : 0);
            st.uniform(3, u_ignTexA, m.ignoreTextureAlpha ? 1 : 0);
            st.uniform(4, u_offset, m.offsetColour ? 1 : 0);
            st.uniform(5, u_alphaTest, pass == Pass::PunchThrough ? (alphaCoverage ? 2 : 1) : 0);
            st.uniform(6, u_fogMode, static_cast<int>(m.fog));
            st.alphaRef(frame.setup.alphaReference);
            if (m.textured) {
                st.texture(texture_for(m.texture));
                st.sampler(g_samplers[m.filtered ? 1 : 0][sampler_wrap(m.wrapU)][sampler_wrap(m.wrapV)]);
            }
            if (draw.gpu >= 0) {   // --gpu-transform: a cached mesh, drawn with the state set above
                di = gpu_models_draw_run(frame, di, [&](const Material& t) {
                    st.texture(texture_for(t.texture));
                    st.sampler(g_samplers[t.filtered ? 1 : 0][sampler_wrap(t.wrapU)][sampler_wrap(t.wrapV)]);
                });
                continue;
            }
            glDrawElements(GL_TRIANGLES, (GLsizei)draw.count, GL_UNSIGNED_INT,
                           reinterpret_cast<const void*>(draw.first * sizeof(uint32_t)));
            triangles += draw.count / 3;
        }
        if (alphaCoverage) glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    glBindSampler(0, 0);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    const GLuint supersampled = supersample_framebuffer();
    if (g_msFbo) {   // resolve MSAA (into the supersampled target under --ssaa)
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_msFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, supersampled ? supersampled : g_fbo);
        glBlitFramebuffer(0, 0, draw_w(), draw_h(), 0, 0, draw_w(), draw_h(), GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    if (supersampled) supersample_resolve(g_fbo, g_renderW, g_renderH);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    timer.end();
    frame.vertices.resize(ownVertices);
    g_lastTriangles = triangles;
    ++g_drawnFrames;
}

void read_pixels(std::vector<uint8_t>& rgb, int& w, int& h) {
    w = g_renderW;
    h = g_renderH;
    rgb.resize((size_t)w * h * 3);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

}  // namespace vs2::render
