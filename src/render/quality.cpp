// Opt-in rendering quality (see quality.h): the supersampled target and its downscale, alpha-weighted mipmaps.
#include "quality.h"
#include "renderer.h"

#include <algorithm>
#include <cstdio>

using namespace vs2gl;

namespace vs2 {
int g_ssaa = 1;
bool g_alphaToCoverage = false;
bool g_alphaMips = false;
bool g_hudEdges = false;   // read by the game (src/game/display.h)
}  // namespace vs2

namespace vs2::render {
namespace {

GLuint g_ssFbo = 0, g_ssColor = 0, g_ssDepth = 0;
GLuint g_downProgram = 0, g_downVao = 0;
GLint u_source = -1, u_factor = -1;

// One output pixel = the average of its factor x factor block of the supersampled image, in linear light (the
// image is treated as gamma 2.2), so edges keep their perceived weight.
const char* const kDownVS = R"(#version 330 core
void main() {
  vec2 corner = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
  gl_Position = vec4(corner, 0.0, 1.0);
})";
const char* const kDownFS = R"(#version 330 core
uniform sampler2D uSource;
uniform int uFactor;
out vec4 oColor;
void main() {
  ivec2 base = ivec2(gl_FragCoord.xy) * uFactor;
  vec3 sum = vec3(0.0);
  for (int y = 0; y < uFactor; ++y)
    for (int x = 0; x < uFactor; ++x)
      sum += pow(texelFetch(uSource, base + ivec2(x, y), 0).rgb, vec3(2.2));
  oColor = vec4(pow(sum / float(uFactor * uFactor), vec3(1.0 / 2.2)), 1.0);
})";

GLuint compile(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        std::fprintf(stderr, "supersample shader: %s\n", log);
    }
    return shader;
}

void specify_storage(int w, int h) {
    glBindTexture(GL_TEXTURE_2D, g_ssColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindRenderbuffer(GL_RENDERBUFFER, g_ssDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, g_depthFormat, w, h);
}

}  // namespace

void supersample_init(int drawW, int drawH) {
    if (g_ssaa <= 1) return;
    glGenFramebuffers(1, &g_ssFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_ssFbo);
    glGenTextures(1, &g_ssColor);
    glGenRenderbuffers(1, &g_ssDepth);
    specify_storage(drawW, drawH);
    glBindTexture(GL_TEXTURE_2D, g_ssColor);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_ssColor, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_ssDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::fprintf(stderr, "supersampling target incomplete, disabled\n");
        g_ssFbo = 0;
        g_ssaa = 1;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_downProgram = glCreateProgram();
    glAttachShader(g_downProgram, compile(GL_VERTEX_SHADER, kDownVS));
    glAttachShader(g_downProgram, compile(GL_FRAGMENT_SHADER, kDownFS));
    glLinkProgram(g_downProgram);
    u_source = glGetUniformLocation(g_downProgram, "uSource");
    u_factor = glGetUniformLocation(g_downProgram, "uFactor");
    glGenVertexArrays(1, &g_downVao);
}

void supersample_resize(int drawW, int drawH) {
    if (g_ssFbo) specify_storage(drawW, drawH);
}

GLuint supersample_framebuffer() { return g_ssFbo; }

void supersample_resolve(GLuint destination, int outW, int outH) {
    glBindFramebuffer(GL_FRAMEBUFFER, destination);
    glViewport(0, 0, outW, outH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glUseProgram(g_downProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_ssColor);
    glBindSampler(0, 0);
    glUniform1i(u_source, 0);
    glUniform1i(u_factor, g_ssaa);
    glBindVertexArray(g_downVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void upload_alpha_weighted_mips(const std::vector<uint32_t>& rgba, int w, int h, int levels) {
    std::vector<uint32_t> level = rgba, next;
    for (int n = 1; n < levels; ++n) {
        const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        next.assign((size_t)nw * nh, 0);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                // The 2x2 block (1x2 or 2x1 once a side is down to one texel).
                uint32_t sum[3] = {0, 0, 0}, plain[3] = {0, 0, 0}, alpha = 0, count = 0;
                for (int dy = 0; dy < (h > 1 ? 2 : 1); ++dy)
                    for (int dx = 0; dx < (w > 1 ? 2 : 1); ++dx) {
                        const uint32_t c = level[(size_t)(2 * y + dy) * w + 2 * x + dx];
                        const uint32_t a = c >> 24;
                        for (int k = 0; k < 3; ++k) {
                            sum[k] += ((c >> (8 * k)) & 0xFF) * a;
                            plain[k] += (c >> (8 * k)) & 0xFF;
                        }
                        alpha += a;
                        ++count;
                    }
                uint32_t out = ((alpha + count / 2) / count) << 24;
                for (int k = 0; k < 3; ++k) {
                    const uint32_t v = alpha ? (sum[k] + alpha / 2) / alpha : (plain[k] + count / 2) / count;
                    out |= std::min(v, 255u) << (8 * k);
                }
                next[(size_t)y * nw + x] = out;
            }
        glTexSubImage2D(GL_TEXTURE_2D, n, 0, 0, nw, nh, GL_RGBA, GL_UNSIGNED_BYTE, next.data());
        level.swap(next);
        w = nw;
        h = nh;
    }
}

}  // namespace vs2::render
