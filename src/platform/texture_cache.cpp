// PVR texture decoding and the GL texture cache (see texture_cache.h).
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dc.h"
#include "registers.h"
#include "ta.h"
#include "renderer.h"
#include "texture_cache.h"

using namespace vs2gl;

namespace vs2 {

// ---------------------------------------------------------------------------
// textures
uint64_t g_texUploads = 0;   // diagnostics: textures decoded + uploaded
extern uint64_t g_texEpoch;   // src/hw/mem.cpp: bumped on VRAM / palette writes
struct TexEntry {
    GLuint id = 0;
    uint64_t gen = 0;
    int w = 0, h = 0;
    uint32_t palHash = 0;
    uint64_t lastUse = 0;
    uint64_t epoch = 0;
};
static std::unordered_map<uint64_t, TexEntry> g_tex;

// Morton (twiddled) order: bit i of y -> bit 2i, bit i of x -> bit 2i+1.
// Coordinates are < 1024, so one 1024-entry bit-spreading table covers both.
static const struct TwiddleLut {
    uint32_t spread[1024];
    TwiddleLut() {
        for (uint32_t v = 0; v < 1024; ++v) {
            uint32_t r = 0;
            for (int i = 0; i < 10; ++i) r |= ((v >> i) & 1) << (2 * i);
            spread[v] = r;
        }
    }
} kTw;
static inline uint32_t twiddle(uint32_t x, uint32_t y) { return kTw.spread[y & 1023] | (kTw.spread[x & 1023] << 1); }
static inline uint32_t c1555(uint16_t c) {
    uint32_t r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31, a = (c & 0x8000) ? 255 : 0;
    return (a << 24) | ((b << 3 | b >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (r << 3 | r >> 2);
}
static inline uint32_t c565(uint16_t c) {
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return 0xFF000000u | ((b << 3 | b >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (r << 3 | r >> 2);
}
static inline uint32_t c4444(uint16_t c) {
    uint32_t a = (c >> 12) & 15, r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
    return (a * 17u) << 24 | (b * 17u) << 16 | (g * 17u) << 8 | (r * 17u);
}
static uint32_t conv16(uint16_t c, int fmt) {
    switch (fmt) {
        case 0: return c1555(c);
        case 1: return c565(c);
        case 2: return c4444(c);
        default: return c565(c);
    }
}
static uint32_t pal_entry(uint32_t idx) {
    const uint32_t* regs = pvr_regs();
    const uint32_t v = regs[(0x1000 >> 2) + (idx & 1023)];
    switch (regs[0x108 >> 2] & 3) {
        case 0: return c1555((uint16_t)v);
        case 1: return c565((uint16_t)v);
        case 2: return c4444((uint16_t)v);
        default: return (v & 0xFF00FF00u) | ((v >> 16) & 0xFF) | ((v & 0xFF) << 16);
    }
}
static uint32_t yuv_to_rgb(int y, int u, int v) {
    float R = y + 1.375f * (v - 128), G = y - 0.6875f * (v - 128) - 0.34375f * (u - 128), B = y + 1.71875f * (u - 128);
    auto cl = [](float f) { return (uint32_t)(f < 0 ? 0 : f > 255 ? 255 : f); };
    return 0xFF000000u | cl(B) << 16 | cl(G) << 8 | cl(R);
}

static uint16_t vr16(uint32_t a) {
    uint16_t v;
    std::memcpy(&v, g_vram + (a & (kVramSize - 2)), 2);
    return v;
}
static uint8_t vr8(uint32_t a) { return g_vram[a & (kVramSize - 1)]; }

static void decode_texture(uint32_t tcw, uint32_t tsp, std::vector<uint32_t>& out, int& w, int& h) {
    w = 8 << ((tsp >> 3) & 7);
    h = 8 << (tsp & 7);
    const bool mip = tcw & (1u << 31), vq = tcw & (1u << 30), scan = tcw & (1u << 26), stride = tcw & (1u << 25);
    const int fmt = (tcw >> 27) & 7;
    uint32_t addr = (tcw & 0x1FFFFF) << 3;
    if (mip) h = w;
    out.assign((size_t)w * h, 0xFFFF00FF);
    static const uint32_t MipPoint[11] = {0x3, 0x4, 0x8, 0x18, 0x58, 0x158, 0x558, 0x1558, 0x5558, 0x15558, 0x55558};
    static const uint32_t VQMip[11] = {0x0, 0x1, 0x2, 0x6, 0x16, 0x56, 0x156, 0x556, 0x1556, 0x5556, 0x15556};
    int lw = 0;
    while ((1 << lw) < w) ++lw;
    const uint32_t minDim = std::min(w, h);
    int lm = 0;
    while ((1u << lm) < minDim) ++lm;  // sizes are powers of two
    const uint32_t mmask = minDim - 1, blockShift = 2 * lm;
    auto tw = [&](uint32_t x, uint32_t y) {   // twiddled index for non-square textures
        if (w <= h) return ((y >> lm) << blockShift) + twiddle(x, y & mmask);
        return ((x >> lm) << blockShift) + twiddle(x & mmask, y);
    };
    if (fmt == 5 || fmt == 6) {   // palettised
        const uint32_t sel = (tcw >> 21) & 0x3F;
        if (mip) addr += fmt == 5 ? MipPoint[lw] / 2 : MipPoint[lw];
        // convert the 16 or 256 palette entries this texture uses once
        const uint32_t base = fmt == 5 ? sel << 4 : (sel >> 4) << 8, count = fmt == 5 ? 16 : 256;
        uint32_t pal[256];
        for (uint32_t k = 0; k < count; ++k) pal[k] = pal_entry(base + k);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t i = tw(x, y);
                uint32_t k;
                if (fmt == 5) {
                    const uint8_t b = vr8(addr + i / 2);
                    k = (i & 1) ? b >> 4 : b & 15;
                } else
                    k = vr8(addr + i);
                out[(size_t)y * w + x] = pal[k];
            }
        return;
    }
    if (vq) {
        const uint32_t book = addr;
        uint32_t idxBase = addr + 2048 + (mip ? VQMip[lw] : 0);
        for (int y = 0; y < h; y += 2)
            for (int x = 0; x < w; x += 2) {
                const uint8_t code = vr8(idxBase + tw(x / 2, y / 2));
                for (int k = 0; k < 4; ++k) {
                    const uint16_t c = vr16(book + code * 8 + k * 2);
                    const int dx = (k >> 1) & 1, dy = k & 1;
                    uint32_t rgba = fmt == 3 ? 0xFF808080u : conv16(c, fmt);
                    out[(size_t)(y + dy) * w + x + dx] = rgba;
                }
            }
        return;
    }
    if (mip) addr += MipPoint[lw] * 2;
    if (scan) {
        int pitch = w;
        if (stride) pitch = (pvr_regs()[0xE4 >> 2] & 31) * 32;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; x += 2) {
                const uint32_t a = addr + ((uint32_t)y * pitch + x) * 2;
                if (fmt == 3) {
                    const uint16_t p0 = vr16(a), p1 = vr16(a + 2);
                    const int u = p0 & 0xFF, y0 = p0 >> 8, v = p1 & 0xFF, y1 = p1 >> 8;
                    out[(size_t)y * w + x] = yuv_to_rgb(y0, u, v);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = yuv_to_rgb(y1, u, v);
                } else {
                    out[(size_t)y * w + x] = conv16(vr16(a), fmt);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = conv16(vr16(a + 2), fmt);
                }
            }
        return;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t i = tw(x, y);
            if (fmt == 3) {
                // twiddled YUV: texel pairs are horizontally adjacent 2x1 blocks
                const uint32_t pi = tw(x & ~1, y);
                const uint16_t p0 = vr16(addr + pi * 2), p1 = vr16(addr + (pi + 2) * 2);
                const int u = p0 & 0xFF, v = p1 & 0xFF, yy = (x & 1) ? p1 >> 8 : p0 >> 8;
                out[(size_t)y * w + x] = yuv_to_rgb(yy, u, v);
            } else {
                out[(size_t)y * w + x] = conv16(vr16(addr + i * 2), fmt);
            }
        }
}

static uint64_t tex_gen(uint32_t tcw, uint32_t tsp) {
    const int w = 8 << ((tsp >> 3) & 7), h = 8 << (tsp & 7);
    const uint32_t addr = (tcw & 0x1FFFFF) << 3;
    uint32_t bytes = (uint32_t)w * h * 2 * ((tcw & (1u << 31)) ? 2 : 1) + 4096;
    if (bytes > kVramSize) bytes = kVramSize;
    uint64_t g = 0;
    for (uint32_t p = addr / 4096; p <= (addr + bytes) / 4096 && p < kVramSize / 4096; ++p)
        g = g * 31 + g_vramPageGen[p];
    return g;
}
static uint32_t pal_hash(uint32_t tcw) {
    const int fmt = (tcw >> 27) & 7;
    if (fmt != 5 && fmt != 6) return 0;
    const uint32_t* regs = pvr_regs();
    const uint32_t sel = (tcw >> 21) & 0x3F;
    const uint32_t start = fmt == 5 ? sel << 4 : (sel >> 4) << 8, n = fmt == 5 ? 16 : 256;
    uint32_t h = 2166136261u ^ (regs[0x108 >> 2] & 3);
    for (uint32_t i = 0; i < n; ++i) h = (h ^ regs[(0x1000 >> 2) + ((start + i) & 1023)]) * 16777619u;
    return h;
}

bool png_write_rgba(const std::string& path, const uint32_t* px, int w, int h);
bool png_read_rgba(const std::string& path, std::vector<uint32_t>& out, int& w, int& h);
std::string g_texPack, g_texDumpDir;
bool g_texDump = false;
static std::unordered_set<uint64_t> g_texReplace;
void texture_pack_init(const std::string& pack, bool dump) {
    g_texPack = pack;
    g_texDump = dump;
    g_texDumpDir = pack + "/dump";
    namespace fs = std::filesystem;
    std::error_code ec;
    if (dump) fs::create_directories(g_texDumpDir, ec);
    for (auto& f : fs::directory_iterator(pack, ec)) {
        const std::string n = f.path().filename().string();
        if (n.size() == 20 && n.substr(16) == ".png") g_texReplace.insert(std::stoull(n.substr(0, 16), nullptr, 16));
    }
    if (!g_texReplace.empty())
        LOGI("texture pack: %zu replacement textures from %s", g_texReplace.size(), pack.c_str());
}

GLuint get_texture(uint32_t tcw, uint32_t tsp) {
    const uint64_t key = ((uint64_t)tcw << 32) | (tsp & 0x3F);
    TexEntry& e = g_tex[key];
    if (e.id && e.epoch == g_texEpoch) return e.id;
    const uint64_t gen = tex_gen(tcw, tsp);
    const uint32_t ph = pal_hash(tcw);
    if (e.id && e.gen == gen && e.palHash == ph) {
        e.epoch = g_texEpoch;
        return e.id;
    }
    ++g_texUploads;
    std::vector<uint32_t> px;
    int w, h;
    decode_texture(tcw, tsp, px, w, h);
    // Texture packs: every texture has a content hash; <pack>/<hash>.png replaces it
    // (any resolution), and dump mode writes the originals out as PNG.
    uint64_t hsh = 1469598103934665603ull ^ ((uint64_t)w << 32 | (uint32_t)h);
    for (uint32_t c : px) {
        hsh ^= c;
        hsh *= 1099511628211ull;
    }
    char hname[32];
    std::snprintf(hname, sizeof hname, "%016llx.png", (unsigned long long)hsh);
    if (g_texDump && !g_texPack.empty()) {
        std::string path = g_texDumpDir + "/" + hname;
        if (FILE* t = std::fopen(path.c_str(), "rb"))
            std::fclose(t);
        else
            png_write_rgba(path, px.data(), w, h);
    }
    if (g_texReplace.count(hsh)) {
        std::vector<uint32_t> rp;
        int rw, rh;
        if (png_read_rgba(g_texPack + "/" + hname, rp, rw, rh)) {
            px.swap(rp);
            w = rw;
            h = rh;
        }
    }
    // Immutable storage, allocated once per size: a texture re-uploaded with
    // the same dimensions (the common case) only has its contents replaced.
    if (e.id && (e.w != w || e.h != h)) {
        glDeleteTextures(1, &e.id);
        e.id = 0;
    }
    if (!e.id) {
        glGenTextures(1, &e.id);
        glBindTexture(GL_TEXTURE_2D, e.id);
        int levels = 1;
        if (g_aniso)
            while ((std::max(w, h) >> levels) > 0) ++levels;
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h);
    } else {
        glBindTexture(GL_TEXTURE_2D, e.id);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (g_aniso) glGenerateMipmap(GL_TEXTURE_2D);
    e.gen = gen;
    e.palHash = ph;
    e.w = w;
    e.h = h;
    e.epoch = g_texEpoch;
    return e.id;
}

}  // namespace vs2

// The renderer's texture lookup: a material's texture is the cached decode of texture memory.
GLuint vs2::render::texture_for(const TextureKey& key) { return get_texture(key.control, key.sizeBits); }
