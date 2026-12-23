// --gpu-transform: cached model meshes and their transform program (see gpu_models.h, docs/13-gpu-transform.md).
#include "gpu_models.h"
#include "renderer.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

#include "frame_builder.h"
#include "gl.h"

using namespace vs2gl;

namespace vs2 {
bool g_gpuTransform = false;
}

namespace vs2::render {
namespace {

// --- Mesh cache -------------------------------------------------------------------------------------------------

struct Mesh {
    uint64_t hash = 0;
    std::vector<GpuVertex> vertices;
    std::vector<uint32_t> indices;   // relative to the mesh's first vertex
    uint32_t baseVertex = 0, firstIndex = 0;   // where it sits in the shared buffers, once uploaded
    bool uploaded = false;
};
// All meshes share one vertex buffer, one index buffer and one vertex array, so consecutive GPU draws only change
// a draw index (see gpu_models_draw_run). A rebuilt mesh is appended again; the old copy is left unused.
struct Arena {
    GLuint vao = 0, vbo = 0, ibo = 0;
    std::vector<GpuVertex> vertices;   // CPU copies, so the GL buffers can be reallocated when they grow
    std::vector<uint32_t> indices;
    size_t vertexCapacity = 0, indexCapacity = 0;   // of the GL buffers
} g_arena;
// The frame's per-draw data: 8 RGBA32F texels per GpuDraw (matrix columns, light, face, face offset, flags).
struct DrawTable {
    GLuint buffer = 0, texture = 0;
    std::vector<float> data;
} g_drawTable;
constexpr GLenum kDrawTableUnit = GL_TEXTURE7;
constexpr GLint kDrawTableUnitIndex = 7;
std::vector<Mesh> g_meshes;
std::unordered_map<uint32_t, uint32_t> g_byAddress;   // block address -> mesh id
GpuModelStats g_stats;

struct StatsAtExit {
    ~StatsAtExit() {
        if (!g_gpuTransform || !std::getenv("VS2_GPU_STATS")) return;
        std::fprintf(stderr,
                     "[gpu-transform] taken: %llu blocks, %llu vertices; drawn: %llu draws, %llu vertices; meshes=%llu "
                     "rebuilt=%llu runs=%llu uniform-copies=%llu\n",
                     (unsigned long long)g_stats.blocksTaken, (unsigned long long)g_stats.verticesTaken,
                     (unsigned long long)g_stats.draws, (unsigned long long)g_stats.vertices,
                     (unsigned long long)g_stats.meshes, (unsigned long long)g_stats.rebuilt, (unsigned long long)g_stats.runs,
                     (unsigned long long)g_stats.uniformCopies);
    }
} g_statsAtExit;

uint64_t content_hash(const std::vector<GpuVertex>& vertices, const std::vector<uint32_t>& strips) {
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t lane[4] = {1469598103934665603ull, 0x9E3779B97F4A7C15ull, 0xC2B2AE3D27D4EB4Full, 0x165667B19E3779F9ull};
    const auto mix = [&](const void* data, size_t bytes) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        size_t i = 0;
        for (; i + 32 <= bytes; i += 32)
            for (int k = 0; k < 4; ++k) {
                uint64_t word;
                std::memcpy(&word, p + i + k * 8, 8);
                lane[k] = (lane[k] ^ word) * kPrime;
            }
        for (; i < bytes; ++i) lane[0] = (lane[0] ^ p[i]) * kPrime;
    };
    mix(vertices.data(), vertices.size() * sizeof(GpuVertex));
    mix(strips.data(), strips.size() * sizeof(uint32_t));
    return ((lane[0] * kPrime ^ lane[1]) * kPrime ^ lane[2]) * kPrime ^ lane[3];
}

// Strips to triangles with the winding the frame builder gives them: the odd triangles of a strip have their first
// two vertices swapped, so every triangle's screen area has the sign the cull test expects.
void triangulate(const std::vector<uint32_t>& strips, std::vector<uint32_t>& indices) {
    indices.clear();
    uint32_t base = 0;
    for (uint32_t length : strips) {
        for (uint32_t i = 2; i < length; ++i) {
            if (i & 1)
                indices.insert(indices.end(), {base + i - 1, base + i - 2, base + i});
            else
                indices.insert(indices.end(), {base + i - 2, base + i - 1, base + i});
        }
        base += length;
    }
}

// --- GL entry points the loader in gl.h does not fetch ------------------------------------------------------------

PFNGLGETACTIVEUNIFORMPROC p_getActiveUniform = nullptr;
PFNGLGETUNIFORMFVPROC p_getUniformfv = nullptr;
PFNGLGETUNIFORMIVPROC p_getUniformiv = nullptr;
PFNGLGETATTACHEDSHADERSPROC p_getAttachedShaders = nullptr;
PFNGLUNIFORMMATRIX4FVPROC p_uniformMatrix4fv = nullptr;
PFNGLUNIFORM1IVPROC p_uniform1iv = nullptr;
PFNGLUNIFORM1FVPROC p_uniform1fv = nullptr;
PFNGLUNIFORM2FVPROC p_uniform2fv = nullptr;
PFNGLUNIFORM3FVPROC p_uniform3fv = nullptr;
PFNGLUNIFORM4FVPROC p_uniform4fv = nullptr;
PFNGLDRAWELEMENTSBASEVERTEXPROC p_drawElementsBaseVertex = nullptr;
PFNGLTEXBUFFERPROC p_texBuffer = nullptr;
PFNGLACTIVETEXTUREPROC p_activeTexture = nullptr;

template <typename T>
void fetch(T& pointer, const char* name) {
    pointer = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
}

// The transform program: this vertex shader and the renderer's own fragment shader (taken from its program, so
// texturing, fog, alpha test and depth are the same code).
const char* const kTransformVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
uniform samplerBuffer uDraws;   // 8 texels per draw: matrix columns, light, face, face offset, flags
uniform int uDraw;
uniform vec2 uScale;
uniform float uXOff;
uniform float uDepthScale;
out vec2 vUV;
out vec4 vBase;
out vec4 vOffs;
noperspective out float vZ;
void main(){
  int d = uDraw * 8;
  mat4 uMatrix = mat4(texelFetch(uDraws, d), texelFetch(uDraws, d + 1), texelFetch(uDraws, d + 2),
                      texelFetch(uDraws, d + 3));
  vec4 uLight = texelFetch(uDraws, d + 4);
  vec4 uFace = texelFetch(uDraws, d + 5);         // A, R, G, B
  vec4 uFaceOffset = texelFetch(uDraws, d + 6);   // A, R, G, B
  vec4 flags = texelFetch(uDraws, d + 7);         // lit, uniform face
  bool uLit = flags.x != 0.0, uUniformFace = flags.y != 0.0;
  vec4 t = uMatrix * vec4(aPos, 1.0);     // (w, screen x * w, screen y * w, depth)
  float invW = 1.0 / t.x;
  vec2 screen = t.yz * invW;
  float intensity = 1.0;
  if (uLit) intensity = uLight.w + max(dot(uLight.xyz, aNormal), 0.0);
  vec3 face = uUniformFace ? vec3(uFace.y) : uFace.yzw;
  vBase = clamp(vec4(face * intensity, uFace.x), 0.0, 1.0);
  vOffs = vec4(0.0, 0.0, 0.0, clamp(uFaceOffset.x, 0.0, 1.0));
  // From here as the renderer's vertex shader does it for a screen-space vertex (x, y, 1/w).
  float w = 1.0 / max(invW, 1e-9);
  vec2 ndc = vec2((screen.x + uXOff) * uScale.x - 1.0, 1.0 - screen.y * uScale.y);
  gl_Position = vec4(ndc * w, uDepthScale, w);   // the renderer's vertex shader says why
  vUV = aUV;
  vZ = invW;
})";

struct Program {
    GLuint id = 0, source = 0;   // ours, and the renderer's it was linked against
    GLint draw = -1, draws = -1;
    struct Copied {
        GLint from, to;
        GLenum type;
        GLint size;
    };
    std::vector<Copied> copied;   // the renderer program's uniforms that also exist in ours
};
Program g_program;

bool make_program(GLuint rendererProgram) {
    if (!p_getActiveUniform) {
        fetch(p_getActiveUniform, "glGetActiveUniform");
        fetch(p_getUniformfv, "glGetUniformfv");
        fetch(p_getUniformiv, "glGetUniformiv");
        fetch(p_getAttachedShaders, "glGetAttachedShaders");
        fetch(p_uniformMatrix4fv, "glUniformMatrix4fv");
        fetch(p_uniform1iv, "glUniform1iv");
        fetch(p_uniform1fv, "glUniform1fv");
        fetch(p_uniform2fv, "glUniform2fv");
        fetch(p_uniform3fv, "glUniform3fv");
        fetch(p_uniform4fv, "glUniform4fv");
        fetch(p_drawElementsBaseVertex, "glDrawElementsBaseVertex");
        fetch(p_texBuffer, "glTexBuffer");
        fetch(p_activeTexture, "glActiveTexture");
    }
    GLuint shaders[4] = {};
    GLsizei count = 0;
    p_getAttachedShaders(rendererProgram, 4, &count, shaders);
    GLuint fragment = 0;
    for (GLsizei i = 0; i < count; ++i) {
        GLint type = 0;
        glGetShaderiv(shaders[i], GL_SHADER_TYPE, &type);
        if (type == GL_FRAGMENT_SHADER) fragment = shaders[i];
    }
    if (!fragment) return false;
    const GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertex, 1, &kTransformVS, nullptr);
    glCompileShader(vertex);
    GLint ok = 0;
    glGetShaderiv(vertex, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(vertex, sizeof log, nullptr, log);
        std::fprintf(stderr, "[gpu-transform] vertex shader: %s\n", log);
        return false;
    }
    Program p;
    p.id = glCreateProgram();
    p.source = rendererProgram;
    glAttachShader(p.id, vertex);
    glAttachShader(p.id, fragment);
    glLinkProgram(p.id);
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p.id, sizeof log, nullptr, log);
        std::fprintf(stderr, "[gpu-transform] link: %s\n", log);
        return false;
    }
    glUseProgram(p.id);
    glUniform1f(glGetUniformLocation(p.id, "uDepthScale"), g_linearDepth ? 1.0f / 65536.0f : 0.0f);
    glUseProgram(rendererProgram);
    p.draw = glGetUniformLocation(p.id, "uDraw");
    p.draws = glGetUniformLocation(p.id, "uDraws");
    GLint uniforms = 0;
    glGetProgramiv(rendererProgram, GL_ACTIVE_UNIFORMS, &uniforms);
    for (GLint i = 0; i < uniforms; ++i) {
        char name[128];
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        p_getActiveUniform(rendererProgram, (GLuint)i, sizeof name, &length, &size, &type, name);
        const GLint to = glGetUniformLocation(p.id, name);
        if (to < 0 || to == p.draws) continue;
        p.copied.push_back({glGetUniformLocation(rendererProgram, name), to, type, size});
    }
    g_program = std::move(p);
    return true;
}

// The renderer program's current uniform values into ours (both are linked from the same fragment shader).
void copy_uniforms() {
    for (const Program::Copied& c : g_program.copied) {
        float f[16];
        GLint n[4];
        switch (c.type) {
            case GL_FLOAT: p_getUniformfv(g_program.source, c.from, f), p_uniform1fv(c.to, 1, f); break;
            case GL_FLOAT_VEC2: p_getUniformfv(g_program.source, c.from, f), p_uniform2fv(c.to, 1, f); break;
            case GL_FLOAT_VEC3: p_getUniformfv(g_program.source, c.from, f), p_uniform3fv(c.to, 1, f); break;
            case GL_FLOAT_VEC4: p_getUniformfv(g_program.source, c.from, f), p_uniform4fv(c.to, 1, f); break;
            default: p_getUniformiv(g_program.source, c.from, n), p_uniform1iv(c.to, 1, n); break;   // int, sampler
        }
    }
}

// Appends the mesh to the shared buffers (growing them when full) and records where it is.
void upload(Mesh& mesh) {
    Arena& a = g_arena;
    if (!a.vao) {
        glGenVertexArrays(1, &a.vao);
        glGenBuffers(1, &a.vbo);
        glGenBuffers(1, &a.ibo);
        glBindVertexArray(a.vao);
        glBindBuffer(GL_ARRAY_BUFFER, a.vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, a.ibo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, x));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, n));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, u));
    }
    mesh.baseVertex = (uint32_t)a.vertices.size();
    mesh.firstIndex = (uint32_t)a.indices.size();
    a.vertices.insert(a.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
    a.indices.insert(a.indices.end(), mesh.indices.begin(), mesh.indices.end());
    glBindVertexArray(a.vao);   // the caller restores the renderer's
    glBindBuffer(GL_ARRAY_BUFFER, a.vbo);
    if (a.vertices.size() > a.vertexCapacity) {
        a.vertexCapacity = std::max<size_t>(a.vertices.size() * 2, 1 << 16);
        glBufferData(GL_ARRAY_BUFFER, a.vertexCapacity * sizeof(GpuVertex), nullptr, GL_STATIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, a.vertices.size() * sizeof(GpuVertex), a.vertices.data());
    } else {
        glBufferSubData(GL_ARRAY_BUFFER, mesh.baseVertex * sizeof(GpuVertex), mesh.vertices.size() * sizeof(GpuVertex),
                        mesh.vertices.data());
    }
    if (a.indices.size() > a.indexCapacity) {
        a.indexCapacity = std::max<size_t>(a.indices.size() * 2, 1 << 17);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, a.indexCapacity * 4, nullptr, GL_STATIC_DRAW);
        glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, a.indices.size() * 4, a.indices.data());
    } else {
        glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, mesh.firstIndex * 4, mesh.indices.size() * 4, mesh.indices.data());
    }
    mesh.uploaded = true;
}

}  // namespace

GpuModelStats& gpu_model_stats() { return g_stats; }

uint32_t gpu_mesh_for(uint32_t address, const std::vector<GpuVertex>& vertices,
                      const std::vector<uint32_t>& stripLengths) {
    ++g_stats.blocksTaken;
    g_stats.verticesTaken += vertices.size();
    const uint64_t hash = content_hash(vertices, stripLengths);
    auto it = g_byAddress.find(address);
    if (it != g_byAddress.end() && g_meshes[it->second].hash == hash) return it->second;
    uint32_t id;
    if (it != g_byAddress.end()) {   // the same place holds another block now: rebuilt in place
        id = it->second;
        ++g_stats.rebuilt;
    } else {
        id = (uint32_t)g_meshes.size();
        g_meshes.emplace_back();
        g_byAddress[address] = id;
        ++g_stats.meshes;
    }
    Mesh& mesh = g_meshes[id];
    mesh.hash = hash;
    mesh.vertices = vertices;
    triangulate(stripLengths, mesh.indices);
    mesh.uploaded = false;
    return id;
}

void gpu_models_begin_frame(const Frame& frame) {
    if (frame.gpuDraws.empty()) return;
    DrawTable& t = g_drawTable;
    t.data.resize(frame.gpuDraws.size() * 32);
    float* out = t.data.data();
    for (const GpuDraw& d : frame.gpuDraws) {
        std::memcpy(out, d.matrix, 16 * sizeof(float));
        std::memcpy(out + 16, d.light, 4 * sizeof(float));
        std::memcpy(out + 20, d.face, 4 * sizeof(float));
        std::memcpy(out + 24, d.faceOffset, 4 * sizeof(float));
        out[28] = d.lit ? 1.0f : 0.0f;
        out[29] = d.uniformFace ? 1.0f : 0.0f;
        out[30] = out[31] = 0.0f;
        out += 32;
    }
    if (!p_texBuffer) {
        fetch(p_texBuffer, "glTexBuffer");
        fetch(p_activeTexture, "glActiveTexture");
    }
    GLint active = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    p_activeTexture(kDrawTableUnit);
    if (!t.buffer) {
        glGenBuffers(1, &t.buffer);
        glGenTextures(1, &t.texture);
        glBindTexture(GL_TEXTURE_BUFFER, t.texture);
        glBindBuffer(GL_TEXTURE_BUFFER, t.buffer);
        p_texBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, t.buffer);
    }
    glBindBuffer(GL_TEXTURE_BUFFER, t.buffer);
    glBufferData(GL_TEXTURE_BUFFER, t.data.size() * sizeof(float), t.data.data(), GL_STREAM_DRAW);
    glBindTexture(GL_TEXTURE_BUFFER, t.texture);
    p_activeTexture((GLenum)active);
}

namespace {
bool same_but_texture(const Material& a, Material b) {
    b.texture = a.texture;
    b.filtered = a.filtered;
    b.wrapU = a.wrapU;
    b.wrapV = a.wrapV;
    return a == b;
}
}  // namespace

size_t gpu_models_draw_run(const Frame& frame, size_t first,
                           const std::function<void(const Material&)>& bindTexture) {
    const Draw& head = frame.draws[first];
    // The renderer's program and vertex array, read again for the frame's first GPU run only.
    static GLint rendererProgram = 0, vertexArray = 0;
    static Material lastMaterial;
    static Pass lastPass = Pass::Opaque;
    static const Frame* lastFrame = nullptr;
    static size_t lastFrameDraws = 0;
    // The last draw of the run: GPU draws of the same material and pass, skipping draws of other passes.
    size_t last = first;
    for (size_t j = first + 1; j < frame.draws.size(); ++j) {
        const Draw& d = frame.draws[j];
        if (d.pass != head.pass) continue;
        if (d.gpu < 0 || !same_but_texture(d.material, head.material)) break;
        last = j;
    }
    const bool firstInFrame = head.gpu == 0 || !g_program.id || lastFrame != &frame ||
                              lastFrameDraws != frame.gpuDraws.size();
    if (firstInFrame) {
        glGetIntegerv(GL_CURRENT_PROGRAM, &rendererProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
        if (g_program.source != (GLuint)rendererProgram && !make_program((GLuint)rendererProgram)) return last;
        lastFrame = &frame;
        lastFrameDraws = frame.gpuDraws.size();
    }
    glUseProgram(g_program.id);
    // The renderer's uniforms only change with the frame, the pass and these material fields (gl_renderer.cpp,
    // draw_frame); the texture and sampler are unit state, which the program does not hold.
    const Material& m = head.material;
    const bool sameUniforms = m.textured == lastMaterial.textured && m.shading == lastMaterial.shading &&
                              m.useVertexAlpha == lastMaterial.useVertexAlpha &&
                              m.ignoreTextureAlpha == lastMaterial.ignoreTextureAlpha &&
                              m.offsetColour == lastMaterial.offsetColour && m.fog == lastMaterial.fog;
    if (firstInFrame || !sameUniforms || head.pass != lastPass) {
        copy_uniforms();
        ++g_stats.uniformCopies;
        glUniform1i(g_program.draws, kDrawTableUnitIndex);
        lastMaterial = head.material;
        lastPass = head.pass;
    }
    ++g_stats.runs;
    int cullState = -1;   // GL_CULL_FACE off; else the front face
    if (g_arena.vao) glBindVertexArray(g_arena.vao);   // upload() binds it too, creating it
    for (size_t j = first; j <= last; ++j) {
        const Draw& frameDraw = frame.draws[j];
        if (frameDraw.pass != head.pass) continue;
        const GpuDraw& draw = frame.gpuDraws[frameDraw.gpu];
        if (draw.mesh >= g_meshes.size()) continue;
        Mesh& mesh = g_meshes[draw.mesh];
        if (mesh.indices.empty()) continue;
        if (!mesh.uploaded) upload(mesh);
        if (j != first && frameDraw.material.textured) bindTexture(frameDraw.material);
        // Back-face culling as the frame builder's screen-area test: screen y points down, so a negative screen
        // area is counter-clockwise in GL's window space.
        const Cull cull = static_cast<Cull>(draw.cull);
        const int wanted = cull == Cull::None ? -1 : (cull == Cull::NegativeArea ? GL_CW : GL_CCW);
        if (wanted != cullState) {
            if (wanted < 0) {
                glDisable(GL_CULL_FACE);
            } else {
                if (cullState < 0) glEnable(GL_CULL_FACE), glCullFace(GL_BACK);
                glFrontFace((GLenum)wanted);
            }
            cullState = wanted;
        }
        glUniform1i(g_program.draw, frameDraw.gpu);
        p_drawElementsBaseVertex(GL_TRIANGLES, (GLsizei)mesh.indices.size(), GL_UNSIGNED_INT,
                                 (void*)(uintptr_t)(mesh.firstIndex * 4u), (GLint)mesh.baseVertex);
        ++g_stats.draws;
        g_stats.vertices += mesh.vertices.size();
    }
    if (cullState >= 0) glDisable(GL_CULL_FACE);
    glBindVertexArray((GLuint)vertexArray);
    glUseProgram((GLuint)rendererProgram);
    return last;
}

}  // namespace vs2::render
