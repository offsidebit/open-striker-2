// Minimal PNG reader/writer (8-bit RGB/RGBA, non-interlaced) on top of zlib.
#include <zlib.h>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace vs2 {

static void be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(x >> 24);
    v.push_back(x >> 16);
    v.push_back(x >> 8);
    v.push_back(x);
}
static uint32_t rd_be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> c;
    be32(c, (uint32_t)data.size());
    c.insert(c.end(), type, type + 4);
    c.insert(c.end(), data.begin(), data.end());
    be32(c, (uint32_t)crc32(0, c.data() + 4, (uInt)(c.size() - 4)));
    fwrite(c.data(), 1, c.size(), f);
}

bool png_write_rgba(const std::string& path, const uint32_t* px, int w, int h) {
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 4 + 1) * h);
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* row = (const uint8_t*)(px + (size_t)y * w);
        raw.insert(raw.end(), row, row + w * 4);
    }
    uLongf zl = compressBound((uLong)raw.size());
    std::vector<uint8_t> z(zl);
    if (compress2(z.data(), &zl, raw.data(), (uLong)raw.size(), 6) != Z_OK) return false;
    z.resize(zl);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ihdr;
    be32(ihdr, w);
    be32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk(f, "IHDR", ihdr);
    chunk(f, "IDAT", z);
    chunk(f, "IEND", {});
    fclose(f);
    return true;
}

static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

bool png_read_rgba(const std::string& path, std::vector<uint32_t>& out, int& w, int& h) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(f);
    if (d.size() < 8 || memcmp(d.data(), "\x89PNG", 4) != 0) return false;
    std::vector<uint8_t> idat;
    int depth = 0, ctype = 0, interlace = 0;
    for (size_t i = 8; i + 12 <= d.size();) {
        const uint32_t len = rd_be32(&d[i]);
        const char* type = (const char*)&d[i + 4];
        const uint8_t* c = &d[i + 8];
        if (i + 12 + len > d.size()) return false;
        if (!memcmp(type, "IHDR", 4)) {
            w = (int)rd_be32(c);
            h = (int)rd_be32(c + 4);
            depth = c[8];
            ctype = c[9];
            interlace = c[12];
        } else if (!memcmp(type, "IDAT", 4))
            idat.insert(idat.end(), c, c + len);
        else if (!memcmp(type, "IEND", 4))
            break;
        i += 12 + len;
    }
    if (depth != 8 || interlace || (ctype != 2 && ctype != 6)) return false;
    const int bpp = ctype == 6 ? 4 : 3;
    std::vector<uint8_t> raw((size_t)(w * bpp + 1) * h);
    uLongf rl = (uLongf)raw.size();
    if (uncompress(raw.data(), &rl, idat.data(), (uLong)idat.size()) != Z_OK) return false;
    out.assign((size_t)w * h, 0);
    std::vector<uint8_t> prev((size_t)w * bpp, 0), cur((size_t)w * bpp);
    for (int y = 0; y < h; ++y) {
        const uint8_t* line = &raw[(size_t)y * (w * bpp + 1)];
        const int ft = line[0];
        for (int x = 0; x < w * bpp; ++x) {
            const int a = x >= bpp ? cur[x - bpp] : 0, b = prev[x], cc = x >= bpp ? prev[x - bpp] : 0;
            int v = line[1 + x];
            switch (ft) {
                case 1: v += a; break;
                case 2: v += b; break;
                case 3: v += (a + b) / 2; break;
                case 4: v += paeth(a, b, cc); break;
            }
            cur[x] = (uint8_t)v;
        }
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = &cur[(size_t)x * bpp];
            out[(size_t)y * w + x] = p[0] | (p[1] << 8) | (p[2] << 16) | ((bpp == 4 ? p[3] : 255u) << 24);
        }
        prev.swap(cur);
    }
    return true;
}

// Screenshots: RGB, uncompressed (stored deflate blocks) - fast, and the
// image/audio oracle hashes these exact bytes.
static uint32_t crc_table[256];
static void crc_init() {
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
static uint32_t crc(const uint8_t* b, size_t n, uint32_t c = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; ++i) c = crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8);
    return c;
}
static void stored_be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(x >> 24);
    v.push_back(x >> 16);
    v.push_back(x >> 8);
    v.push_back(x);
}
static void stored_chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> c;
    stored_be32(c, (uint32_t)data.size());
    c.insert(c.end(), type, type + 4);
    c.insert(c.end(), data.begin(), data.end());
    uint32_t cr = crc(c.data() + 4, c.size() - 4) ^ 0xFFFFFFFFu;
    stored_be32(c, cr);
    fwrite(c.data(), 1, c.size(), f);
}
void write_png(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h) {
    static bool init = false;
    if (!init) {
        crc_init();
        init = true;
    }
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 3 + 1) * h);
    for (int y = h - 1; y >= 0; --y) {
        raw.push_back(0);
        raw.insert(raw.end(), &rgb[(size_t)y * w * 3], &rgb[(size_t)y * w * 3] + w * 3);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t x : raw) {
        a = (a + x) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t i = 0; i < raw.size(); i += 65535) {
        size_t n = std::min<size_t>(65535, raw.size() - i);
        z.push_back(i + n == raw.size() ? 1 : 0);
        z.push_back(n & 0xFF);
        z.push_back(n >> 8);
        z.push_back(~n & 0xFF);
        z.push_back((~n >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + i, raw.begin() + i + n);
    }
    stored_be32(z, (b << 16) | a);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ihdr;
    stored_be32(ihdr, w);
    stored_be32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    stored_chunk(f, "IHDR", ihdr);
    stored_chunk(f, "IDAT", z);
    stored_chunk(f, "IEND", {});
    fclose(f);
}

}  // namespace vs2
