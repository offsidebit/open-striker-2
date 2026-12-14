// PVR texture decoding and the GL texture cache (see texture_cache.h).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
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
#include "texture_decode.h"
#include "texture_uploads.h"
#include "texture_upscale.h"
#include "quality.h"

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
    uint64_t upscalePending = 0;   // --tex-upscale: the upscaled texture being made (texture_upscale.h)
};
static std::unordered_map<uint64_t, TexEntry> g_tex;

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
static uint16_t vr16(uint32_t a) {
    uint16_t v;
    std::memcpy(&v, g_vram + (a & (kVramSize - 2)), 2);
    return v;
}
static uint8_t vr8(uint32_t a) { return g_vram[a & (kVramSize - 1)]; }

static void decode_texture(uint32_t tcw, uint32_t tsp, std::vector<uint32_t>& out, int& w, int& h) {
    decode_pvr_texture(tcw, tsp, out, w, h, vr8, vr16, pal_entry, [] { return (pvr_regs()[0xE4 >> 2] & 31) * 32; });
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

// Texture packs: every texture has a content hash; <pack>/<hash>.png replaces it (any resolution), and dump mode
// writes the originals out as PNG.
static bool apply_texture_pack(std::vector<uint32_t>& px, int& w, int& h) {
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
            return true;
        }
    }
    return false;
}

// VS2_TEX_STATS=1: GPU memory the textures hold (level 0, and a third more with mipmaps).
static int64_t g_texResidentBytes = 0, g_texResidentPeak = 0;
static int64_t texture_bytes(int w, int h) { return int64_t(w) * h * 4 * (g_aniso ? 4 : 3) / 3; }
static void resident(int64_t bytes) {
    g_texResidentBytes += bytes;
    g_texResidentPeak = std::max(g_texResidentPeak, g_texResidentBytes);
}
static struct ResidentAtExit {
    ~ResidentAtExit() {
        if (std::getenv("VS2_TEX_STATS"))
            std::fprintf(stderr, "[tex] GPU texture memory: %.1f MB now, %.1f MB peak\n", g_texResidentBytes / 1048576.0,
                         g_texResidentPeak / 1048576.0);
    }
} g_residentAtExit;

// Puts the decoded rows `px` (`w` x `h`) into the GL texture `id` of storage size `storedW` x `storedH`, after the
// texture pack. Immutable storage, allocated once per size: a texture re-uploaded with the same dimensions (the
// common case) only has its contents replaced.
static void place(GLuint& id, int& storedW, int& storedH, const std::vector<uint32_t>& px, int w, int h) {
    if (id && (storedW != w || storedH != h)) {
        glDeleteTextures(1, &id);
        resident(-texture_bytes(storedW, storedH));
        id = 0;
    }
    if (!id) {
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        int levels = 1;
        if (g_aniso)
            while ((std::max(w, h) >> levels) > 0) ++levels;
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h);
        resident(texture_bytes(w, h));
    } else {
        glBindTexture(GL_TEXTURE_2D, id);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (g_aniso) {
        if (g_alphaMips) {   // --alpha-mips: transparent texels do not darken the smaller levels
            int levels = 1;
            while ((std::max(w, h) >> levels) > 0) ++levels;
            render::upload_alpha_weighted_mips(px, w, h, levels);
        } else {
            glGenerateMipmap(GL_TEXTURE_2D);
        }
    }
    storedW = w;
    storedH = h;
}

// --tex-upscale: the texture as decoded is placed now and replaced by its upscaled version when that is made
// (finish_upscale), unless it is ready already.
static void upload(GLuint& id, int& storedW, int& storedH, uint64_t& upscalePending, std::vector<uint32_t>& px, int w,
                   int h) {
    ++g_texUploads;
    upscalePending = 0;
    if (!apply_texture_pack(px, w, h))
        if (render::UpscaledTexels upscaled = render::texture_upscale(px, w, h, upscalePending)) {
            place(id, storedW, storedH, *upscaled, w, h);
            return;
        }
    place(id, storedW, storedH, px, w, h);
}

static void finish_upscale(GLuint& id, int& storedW, int& storedH, uint64_t& upscalePending) {
    int w = 0, h = 0;
    bool gone = false;
    const render::UpscaledTexels upscaled = render::texture_upscale_ready(upscalePending, w, h, gone);
    if (upscaled) place(id, storedW, storedH, *upscaled, w, h);
    if (upscaled || gone) upscalePending = 0;
}

static void release_stored(render::GpuTexture& gpu) {
    if (gpu.id) resident(-texture_bytes(gpu.w, gpu.h));
    glDeleteTextures(1, &gpu.id);
}

// A texture the game loaded (render/texture_uploads.h): made once from its decoded rows, and again for a palettised
// one when its palette changed.
static GLuint stored_texture(render::StoredTexture& stored, uint32_t tcw, uint32_t tsp) {
    render::GpuTexture* made = nullptr;
    for (render::GpuTexture& candidate : stored.gpu)
        if (candidate.control == tcw) made = &candidate;
    if (!made) {
        made = &stored.gpu.emplace_back();
        made->control = tcw;
    }
    render::GpuTexture& gpu = *made;
    if (gpu.upscalePending) finish_upscale(gpu.id, gpu.w, gpu.h, gpu.upscalePending);
    uint32_t paletteHash = 0;
    if (gpu.id) {
        if (!stored.palettised || gpu.paletteEpoch == g_texEpoch) return gpu.id;
        paletteHash = pal_hash(tcw);
        gpu.paletteEpoch = g_texEpoch;
        if (paletteHash == gpu.paletteHash) return gpu.id;
    } else if (stored.palettised) {
        paletteHash = pal_hash(tcw);
    }
    static bool releaseSet = false;
    if (!releaseSet) {
        render::texture_store_set_release(release_stored);
        releaseSet = true;
    }
    std::vector<uint32_t> px;
    render::texture_rgba(stored, tcw, pal_entry, px);
    if (render::texture_check_enabled()) {
        std::vector<uint32_t> fromMemory;
        int mw, mh;
        decode_texture(tcw, tsp, fromMemory, mw, mh);
        auto& stats = render::texture_upload_stats();
        ++stats.checked;
        if (mw != stored.w || mh != stored.h || fromMemory != px) {
            ++stats.mismatched;
            std::fprintf(stderr, "[tex] MISMATCH tcw=%08x tsp=%02x\n", tcw, tsp & 0x3F);
        }
    }
    upload(gpu.id, gpu.w, gpu.h, gpu.upscalePending, px, stored.w, stored.h);
    gpu.paletteHash = paletteHash;
    gpu.paletteEpoch = g_texEpoch;
    return gpu.id;
}

GLuint get_texture(uint32_t tcw, uint32_t tsp) {
    // A texture the game loaded through kmLoadTexture: one lookup, no texture memory read.
    if (render::StoredTexture* stored = render::texture_stored(tcw, tsp & 0x3F))
        return stored_texture(*stored, tcw, tsp);
    // Anything else is decoded from texture memory, again when its pages or the palette changed.
    const uint64_t key = ((uint64_t)tcw << 32) | (tsp & 0x3F);
    TexEntry& e = g_tex[key];
    if (e.upscalePending) finish_upscale(e.id, e.w, e.h, e.upscalePending);
    if (e.id && e.epoch == g_texEpoch) return e.id;
    const uint64_t gen = tex_gen(tcw, tsp);
    const uint32_t ph = pal_hash(tcw);
    if (e.id && e.gen == gen && e.palHash == ph) {
        e.epoch = g_texEpoch;
        return e.id;
    }
    std::vector<uint32_t> px;
    int w, h;
    decode_texture(tcw, tsp, px, w, h);
    upload(e.id, e.w, e.h, e.upscalePending, px, w, h);
    e.gen = gen;
    e.palHash = ph;
    e.epoch = g_texEpoch;
    return e.id;
}

}  // namespace vs2

// The renderer's texture lookup: a material's texture is the cached decode of texture memory.
GLuint vs2::render::texture_for(const TextureKey& key) { return get_texture(key.control, key.sizeBits); }
