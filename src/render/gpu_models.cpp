// --gpu-transform: cached model meshes and their transform program (see gpu_models.h, docs/13-gpu-transform.md).
#include "gpu_models.h"

#include <SDL2/SDL.h>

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
    std::vector<uint32_t> indices;
    GLuint vao = 0, vbo = 0, ibo = 0;
    bool uploaded = false;
};
std::vector<Mesh> g_meshes;
std::unordered_map<uint32_t, uint32_t> g_byAddress;   // block address -> mesh id
GpuModelStats g_stats;

struct StatsAtExit {
    ~StatsAtExit() {
        if (!g_gpuTransform || !std::getenv("VS2_GPU_STATS")) return;
        std::fprintf(stderr,
                     "[gpu-transform] taken: %llu blocks, %llu vertices; drawn: %llu draws, %llu vertices; meshes=%llu "
                     "rebuilt=%llu\n",
                     (unsigned long long)g_stats.blocksTaken, (unsigned long long)g_stats.verticesTaken,
                     (unsigned long long)g_stats.draws, (unsigned long long)g_stats.vertices,
                     (unsigned long long)g_stats.meshes, (unsigned long long)g_stats.rebuilt);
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
uniform mat4 uMatrix;
uniform vec4 uLight;
uniform int uLit;
uniform vec4 uFace;        // A, R, G, B
uniform vec4 uFaceOffset;  // A, R, G, B
uniform int uUniformFace;
uniform vec2 uScale;
uniform float uXOff;
out vec2 vUV;
out vec4 vBase;
out vec4 vOffs;
noperspective out float vZ;
void main(){
  vec4 t = uMatrix * vec4(aPos, 1.0);     // (w, screen x * w, screen y * w, depth)
  float invW = 1.0 / t.x;
  vec2 screen = t.yz * invW;
  float intensity = 1.0;
  if (uLit != 0) intensity = uLight.w + max(dot(uLight.xyz, aNormal), 0.0);
  vec3 face = uUniformFace != 0 ? vec3(uFace.y) : uFace.yzw;
  vBase = clamp(vec4(face * intensity, uFace.x), 0.0, 1.0);
  vOffs = vec4(0.0, 0.0, 0.0, clamp(uFaceOffset.x, 0.0, 1.0));
  // From here as the renderer's vertex shader does it for a screen-space vertex (x, y, 1/w).
  float w = 1.0 / max(invW, 1e-9);
  vec2 ndc = vec2((screen.x + uXOff) * uScale.x - 1.0, 1.0 - screen.y * uScale.y);
  gl_Position = vec4(ndc * w, 0.0, w);
  vUV = aUV;
  vZ = invW;
})";

struct Program {
    GLuint id = 0, source = 0;   // ours, and the renderer's it was linked against
    GLint matrix = -1, light = -1, lit = -1, face = -1, faceOffset = -1, uniformFace = -1;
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
    p.matrix = glGetUniformLocation(p.id, "uMatrix");
    p.light = glGetUniformLocation(p.id, "uLight");
    p.lit = glGetUniformLocation(p.id, "uLit");
    p.face = glGetUniformLocation(p.id, "uFace");
    p.faceOffset = glGetUniformLocation(p.id, "uFaceOffset");
    p.uniformFace = glGetUniformLocation(p.id, "uUniformFace");
    GLint uniforms = 0;
    glGetProgramiv(rendererProgram, GL_ACTIVE_UNIFORMS, &uniforms);
    for (GLint i = 0; i < uniforms; ++i) {
        char name[128];
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        p_getActiveUniform(rendererProgram, (GLuint)i, sizeof name, &length, &size, &type, name);
        const GLint to = glGetUniformLocation(p.id, name);
        if (to < 0) continue;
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

void upload(Mesh& mesh) {
    if (!mesh.vao) {
        glGenVertexArrays(1, &mesh.vao);
        glGenBuffers(1, &mesh.vbo);
        glGenBuffers(1, &mesh.ibo);
    }
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, mesh.vertices.size() * sizeof(GpuVertex), mesh.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.indices.size() * 4, mesh.indices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, n));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), (void*)offsetof(GpuVertex, u));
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

void gpu_models_draw(const Frame& frame, const Draw& frameDraw) {
    const GpuDraw& draw = frame.gpuDraws[frameDraw.gpu];
    if (draw.mesh >= g_meshes.size()) return;
    Mesh& mesh = g_meshes[draw.mesh];
    if (mesh.indices.empty()) return;
    // The renderer's program and vertex array, read again for the frame's first GPU draw only.
    static GLint rendererProgram = 0, vertexArray = 0;
    static Material lastMaterial;
    static Pass lastPass = Pass::Opaque;
    const bool firstInFrame = frameDraw.gpu == 0 || !g_program.id;
    if (firstInFrame) {
        glGetIntegerv(GL_CURRENT_PROGRAM, &rendererProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
        if (g_program.source != (GLuint)rendererProgram && !make_program((GLuint)rendererProgram)) return;
    }
    if (!mesh.uploaded) upload(mesh);
    glUseProgram(g_program.id);
    if (firstInFrame || frameDraw.material != lastMaterial || frameDraw.pass != lastPass) {
        copy_uniforms();   // the renderer's uniforms only change with the material, the pass and the frame
        lastMaterial = frameDraw.material;
        lastPass = frameDraw.pass;
    }
    p_uniformMatrix4fv(g_program.matrix, 1, GL_FALSE, draw.matrix);
    p_uniform4fv(g_program.light, 1, draw.light);
    glUniform1i(g_program.lit, draw.lit ? 1 : 0);
    p_uniform4fv(g_program.face, 1, draw.face);
    p_uniform4fv(g_program.faceOffset, 1, draw.faceOffset);
    glUniform1i(g_program.uniformFace, draw.uniformFace ? 1 : 0);
    // Back-face culling as the frame builder's screen-area test: screen y points down, so a negative screen area
    // is counter-clockwise in GL's window space.
    const Cull cull = static_cast<Cull>(draw.cull);
    if (cull != Cull::None) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(cull == Cull::NegativeArea ? GL_CW : GL_CCW);
    }
    glBindVertexArray(mesh.vao);
    glDrawElements(GL_TRIANGLES, (GLsizei)mesh.indices.size(), GL_UNSIGNED_INT, nullptr);
    if (cull != Cull::None) glDisable(GL_CULL_FACE);
    glBindVertexArray((GLuint)vertexArray);
    glUseProgram((GLuint)rendererProgram);
    ++g_stats.draws;
    g_stats.vertices += mesh.vertices.size();
}

}  // namespace vs2::render
