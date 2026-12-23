// Textures decoded at load time (see texture_uploads.h).
#include "texture_uploads.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <unordered_map>

#include "dc.h"
#include "texture_decode.h"

namespace vs2::render {
namespace {

struct Run {
    uint32_t offset;               // where the texels sit in texture memory
    std::vector<uint8_t> texels;   // as loaded
};

struct Entry {
    StoredTexture texture;
    std::vector<Run> runs;
    // VS2_CHECK_TEXTURES: the page generation of the runs when texture memory last matched them.
    uint64_t checkedGeneration = 0;
    bool checked = false;
};

std::unordered_map<uint64_t, Entry> g_stored;          // by key()

// The latest answers of g_stored, which every draw asks for its texture; emptied when a texture comes or goes.
struct Found {
    uint64_t key = ~uint64_t{0};   // (no texture's key: its size bits are above 0x3F)
    Entry* entry = nullptr;
};
std::array<Found, 256> g_found;
Entry* find_stored(uint64_t k) {
    Found& found = g_found[((k >> 32) ^ (k >> 40)) & (g_found.size() - 1)];
    if (found.key != k) {
        const auto it = g_stored.find(k);
        found = {k, it == g_stored.end() ? nullptr : &it->second};
    }
    return found.entry;
}

std::multimap<uint32_t, uint64_t> g_byOffset;          // run offset -> key, to drop textures a new load overlaps
void (*g_release)(GpuTexture&) = nullptr;

bool palettised_format(uint32_t tcw) {
    const uint32_t format = (tcw >> 27) & 7;
    return format == 5 || format == 6;
}

// A palettised texture's control word carries its palette selection (bits 21..26), which polygons choose when they
// draw it: the texels are the same, so the key leaves it out.
constexpr uint32_t kPaletteSelect = 0x3Fu << 21;
uint64_t key(uint32_t tcw, uint32_t sizeBits) {
    if (palettised_format(tcw)) tcw &= ~kPaletteSelect;
    return (uint64_t)tcw << 32 | (sizeBits & 0x3F);
}

struct StatsPrinter {
    TextureUploadStats stats;
    ~StatsPrinter() {
        if (!std::getenv("VS2_TEX_STATS")) return;
        std::fprintf(stderr,
                     "[tex] loads decoded at load: %llu stored, %llu not taken; lookups: %llu served, %llu missed; "
                     "VS2_CHECK_TEXTURES: %llu lookups not matching texture memory, %llu textures compared, %llu "
                     "differ; %llu texture memory moves moved %llu stored textures\n",
                     (unsigned long long)stats.stored, (unsigned long long)stats.rejected,
                     (unsigned long long)stats.served, (unsigned long long)stats.missed,
                     (unsigned long long)stats.notMatching, (unsigned long long)stats.checked,
                     (unsigned long long)stats.mismatched, (unsigned long long)stats.moves,
                     (unsigned long long)stats.moved);
        for (int format = 0; format < 8; ++format)
            if (stats.missedByFormat[format])
                std::fprintf(stderr, "[tex] missed, pixel format %d: %llu\n", format,
                             (unsigned long long)stats.missedByFormat[format]);
    }
} g_stats;

// Takes the stored texture `k` (which must exist) out of the store.
Entry take(uint64_t k) {
    const auto it = g_stored.find(k);
    for (const Run& run : it->second.runs) {
        for (auto at = g_byOffset.lower_bound(run.offset); at != g_byOffset.end() && at->first == run.offset; ++at)
            if (at->second == k) {
                g_byOffset.erase(at);
                break;
            }
    }
    Entry e = std::move(it->second);
    g_stored.erase(it);
    g_found.fill({});
    return e;
}

void forget(uint64_t k) {
    if (!g_stored.count(k)) return;
    Entry e = take(k);
    if (g_release)
        for (GpuTexture& gpu : e.texture.gpu) g_release(gpu);
}

void put(uint64_t k, Entry&& e) {
    forget(k);
    Entry& stored = g_stored[k] = std::move(e);
    g_found.fill({});
    for (const Run& run : stored.runs) g_byOffset.emplace(run.offset, k);
}

// Drops the stored textures with a run overlapping [offset, offset + bytes).
void forget_overlapping(uint32_t offset, uint32_t bytes) {
    constexpr uint32_t kLongestRun = 4u << 20;
    std::vector<uint64_t> overlapped;
    for (auto it = g_byOffset.lower_bound(offset >= kLongestRun ? offset - kLongestRun : 0);
         it != g_byOffset.end() && it->first < offset + bytes; ++it) {
        for (const Run& run : g_stored.at(it->second).runs)
            if (run.offset == it->first && run.offset + run.texels.size() > offset) overlapped.push_back(it->second);
    }
    for (const uint64_t k : overlapped) forget(k);
}

uint64_t page_generation(const std::vector<Run>& runs) {
    uint64_t g = 0;
    for (const Run& run : runs)
        for (uint32_t page = run.offset / 4096; page <= (run.offset + run.texels.size() - 1) / 4096; ++page)
            g = g * 31 + g_vramPageGen[page];
    return g;
}

}  // namespace

TextureUploadStats& texture_upload_stats() { return g_stats.stats; }

bool texture_check_enabled() {
    static const bool enabled = std::getenv("VS2_CHECK_TEXTURES") != nullptr;
    return enabled;
}

void texture_store_set_release(void (*release)(GpuTexture&)) { g_release = release; }

void texture_upload(uint32_t tcw, uint32_t sizeBits, const TexelRun* runs, int count) {
    for (int i = 0; i < count; ++i) {
        if (runs[i].bytes == 0 || (runs[i].vramOffset & (kVramSize - 1)) + runs[i].bytes > kVramSize) {
            ++g_stats.stats.rejected;
            return;
        }
        forget_overlapping(runs[i].vramOffset & (kVramSize - 1), runs[i].bytes);
    }
    const int format = (tcw >> 27) & 7;
    const bool stride = tcw & (1u << 25);
    if (format == 7 || stride || count <= 0) {
        ++g_stats.stats.rejected;
        return;
    }
    Entry e;
    for (int i = 0; i < count; ++i)
        e.runs.push_back({runs[i].vramOffset & (kVramSize - 1),
                          std::vector<uint8_t>(runs[i].texels, runs[i].texels + runs[i].bytes)});
    // The decoder reads texture memory addresses; here they must fall inside the loaded runs.
    bool outside = false;
    const auto at = [&](uint32_t a, uint32_t size) -> const uint8_t* {
        for (const Run& run : e.runs)
            if (a >= run.offset && a + size <= run.offset + run.texels.size()) return &run.texels[a - run.offset];
        outside = true;
        return nullptr;
    };
    const auto read8 = [&](uint32_t a) -> uint8_t {
        const uint8_t* p = at(a & (kVramSize - 1), 1);
        return p ? *p : 0;
    };
    const auto read16 = [&](uint32_t a) -> uint16_t {
        uint16_t v = 0;
        if (const uint8_t* p = at(a & (kVramSize - 2), 2)) std::memcpy(&v, p, 2);
        return v;
    };
    // Palettised: decoded with palette selection 0 and an "entry i is i" palette, which leaves every texel's index.
    StoredTexture& t = e.texture;
    t.palettised = palettised_format(tcw);
    decode_pvr_texture(t.palettised ? tcw & ~kPaletteSelect : tcw, sizeBits, t.rows, t.w, t.h, read8, read16,
                       [](uint32_t index) { return index; }, [] { return 0; });
    if (outside) {
        ++g_stats.stats.rejected;
        return;
    }
    put(key(tcw, sizeBits), std::move(e));
    ++g_stats.stats.stored;
}

void texture_memory_moved(uint32_t destination, uint32_t source, uint32_t bytes) {
    ++g_stats.stats.moves;
    destination &= kVramSize - 1;
    source &= kVramSize - 1;
    if (bytes == 0 || destination == source) return;
    // The textures that move: every run inside the source range.
    std::vector<std::pair<uint64_t, Entry>> moving;
    {
        std::vector<uint64_t> keys;
        constexpr uint32_t kLongestRun = 4u << 20;
        for (auto it = g_byOffset.lower_bound(source >= kLongestRun ? source - kLongestRun : 0);
             it != g_byOffset.end() && it->first < source + bytes; ++it)
            keys.push_back(it->second);
        for (const uint64_t k : keys) {
            const auto found = g_stored.find(k);
            if (found == g_stored.end()) continue;
            bool inside = true, touches = false;
            for (const Run& run : found->second.runs) {
                const uint32_t end = run.offset + run.texels.size();
                if (run.offset < source + bytes && end > source) touches = true;
                if (run.offset < source || end > source + bytes) inside = false;
            }
            if (touches && inside) moving.emplace_back(k, take(k));
        }
    }
    // What the move overwrites, and what was only partly moved, is gone.
    forget_overlapping(destination, bytes);
    forget_overlapping(source, bytes);
    const uint32_t delta = destination - source;   // modulo 2^32, as the texture control word's address field
    for (auto& [oldKey, e] : moving) {
        const uint32_t tcw = static_cast<uint32_t>(oldKey >> 32);
        const uint32_t movedTcw = (tcw & ~0x1FFFFFu) | (((tcw & 0x1FFFFF) + (delta >> 3)) & 0x1FFFFF);
        for (Run& run : e.runs) run.offset += delta;
        // Its GL textures stay good (same texels); they are found by the control word they were made for.
        for (GpuTexture& gpu : e.texture.gpu) gpu.control = (gpu.control & ~0x1FFFFFu) | (movedTcw & 0x1FFFFF);
        e.checked = false;
        put((uint64_t)movedTcw << 32 | (oldKey & 0x3F), std::move(e));
        ++g_stats.stats.moved;
    }
}

StoredTexture* texture_stored(uint32_t tcw, uint32_t sizeBits) {
    const uint64_t k = key(tcw, sizeBits);
    Entry* const found = find_stored(k);
    if (!found) {
        ++g_stats.stats.missed;
        ++g_stats.stats.missedByFormat[(tcw >> 27) & 7];
        return nullptr;
    }
    Entry& e = *found;
    if (texture_check_enabled()) {
        // Every write of these texels goes through texture_upload, so texture memory still holds them; checked when
        // anything wrote their pages since.
        const uint64_t generation = page_generation(e.runs);
        if (!e.checked || generation != e.checkedGeneration) {
            bool same = true;
            for (const Run& run : e.runs)
                same = same && std::memcmp(g_vram + run.offset, run.texels.data(), run.texels.size()) == 0;
            if (!same) {
                ++g_stats.stats.notMatching;
                std::fprintf(stderr, "[tex] NOT MATCHING texture memory: tcw=%08x size=%02x\n", tcw, sizeBits & 0x3F);
            }
            e.checked = true;
            e.checkedGeneration = generation;
        }
    }
    ++g_stats.stats.served;
    return &e.texture;
}

void texture_rgba(const StoredTexture& texture, uint32_t tcw, uint32_t (*palette)(uint32_t),
                  std::vector<uint32_t>& out) {
    if (!texture.palettised) {
        out = texture.rows;
        return;
    }
    // The decoder's palette lookup for this selection: entry k of the texture is palette entry base + k.
    const uint32_t select = (tcw >> 21) & 0x3F;
    const bool fourBit = ((tcw >> 27) & 7) == 5;
    const uint32_t base = fourBit ? select << 4 : (select >> 4) << 8, count = fourBit ? 16 : 256;
    uint32_t colours[256];
    for (uint32_t entry = 0; entry < count; ++entry) colours[entry] = palette(base + entry);
    out.resize(texture.rows.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = colours[texture.rows[i]];
}

}  // namespace vs2::render
