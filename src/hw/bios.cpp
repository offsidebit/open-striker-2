// High-level replacement for the Dreamcast BIOS: syscall vectors, GD-ROM
// commands served from the user's disc image, flash ROM, system info.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstring>
#include <vector>
#include "dc.h"

namespace vs2 {

// ---------------------------------------------------------------------------
// disc image (.cdi as produced for this game: 2336-byte sectors, user data at 0)
static const uint8_t* g_disc = nullptr;
static size_t g_discSize = 0;
static size_t g_baseLow = 0, g_baseHigh = 0;
static bool g_haveLow = false, g_haveHigh = false;
constexpr uint32_t kSec = 2336;

bool disc_open(const std::string& path) {
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    fstat(fd, &st);
    g_discSize = (size_t)st.st_size;
    g_disc = (const uint8_t*)mmap(nullptr, g_discSize, PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (g_disc == MAP_FAILED) {
        g_disc = nullptr;
        return false;
    }
    // Locate ISO9660 primary volume descriptors ("\x01CD001\x01").
    const uint8_t sig[] = {1, 'C', 'D', '0', '0', '1', 1};
    for (size_t off = 0; off + 2048 < g_discSize;) {
        const void* hit = memmem(g_disc + off, g_discSize - off, sig, sizeof sig);
        if (!hit) break;
        size_t pvd = (const uint8_t*)hit - g_disc;
        off = pvd + 1;
        if (pvd < 16 * kSec) continue;
        uint32_t vsize, root;
        std::memcpy(&vsize, g_disc + pvd + 80, 4);
        std::memcpy(&root, g_disc + pvd + 158, 4);
        if (!(vsize > 0 && vsize < 700000 && root > 16 && root < 700000)) continue;
        size_t base = pvd - 16 * kSec;
        if (root > 30000) {
            if (!g_haveHigh) {
                g_baseHigh = base;
                g_haveHigh = true;
            }
        } else if (!g_haveLow) {
            g_baseLow = base;
            g_haveLow = true;
        }
        if (g_haveLow && g_haveHigh) break;   // both sessions found: the rest of the image needs no scan
    }
    // The scan faulted in every page it read. Release them from this process (the file stays in the page cache only
    // as long as the kernel wants) and read the image at random from now on: sectors are paged in as the game asks.
    madvise(const_cast<uint8_t*>(g_disc), g_discSize, MADV_DONTNEED);
    madvise(const_cast<uint8_t*>(g_disc), g_discSize, MADV_RANDOM);
    LOGI("disc: %s  low-density base=%#zx  high-density base=%#zx", path.c_str(), g_baseLow, g_baseHigh);
    return g_haveHigh;
}

uint64_t g_bench_gdReads = 0;   // diagnostics: sectors read
bool disc_read(uint32_t lba, uint32_t count, uint8_t* dst) {
    g_bench_gdReads += count;
    for (uint32_t i = 0; i < count; ++i, ++lba) {
        size_t o;
        if (lba >= 45000) {
            if (!g_haveHigh) return false;
            o = g_baseHigh + (size_t)(lba - 45000) * kSec;
        } else {
            if (!g_haveLow) return false;
            o = g_baseLow + (size_t)lba * kSec - (g_baseLow ? 0 : 0);
        }
        if (o + 2048 > g_discSize) {
            std::memset(dst + i * 2048, 0, 2048);
            continue;
        }
        std::memcpy(dst + i * 2048, g_disc + o, 2048);
    }
    return true;
}

// ---------------------------------------------------------------------------
// flash ROM (128 KB). Factory partition carries the region string.
static uint8_t g_flash[0x20000];
int g_language = 1;   // English

static void flash_init() {
    std::memset(g_flash, 0xFF, sizeof g_flash);
    const char factory[] = "00100";   // region '1' = USA? (byte 2), broadcast etc.
    std::memcpy(g_flash + 0x1A000, factory, 5);
    std::memcpy(g_flash + 0x1A002, "1", 1);
    const uint8_t id[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
    std::memcpy(g_flash + 0x1A056, id, 8);
    // User partition (0x1C000, 256 x 64-byte blocks): Katana header, one
    // SYSCFG block (id 5) and the allocation bitmap in the last block.
    uint8_t* up = g_flash + 0x1C000;
    std::memcpy(up, "KATANA_FLASH____", 16);
    up[16] = 2;
    up[17] = 0;
    uint8_t* blk = up + 64;
    std::memset(blk, 0xFF, 64);
    blk[0] = 5;
    blk[1] = 0;  // block id: SYSCFG
    const uint32_t secs = 1577836800u;            // set-date (secs since 1950), any valid value
    std::memcpy(blk + 2, &secs, 4);
    blk[6] = 0;                                   // unknown
    blk[7] = (uint8_t)g_language;                 // 0 JP, 1 EN, 2 DE, 3 FR, 4 ES, 5 IT
    blk[8] = 0;                                   // stereo
    blk[9] = 0;                                   // autostart on
    std::memset(blk + 10, 0, 4);
    uint32_t n = 0xFFFF;
    for (int i = 0; i < 62; ++i) {
        n ^= blk[i] << 8;
        for (int k = 0; k < 8; ++k) n = (n & 0x8000) ? (n << 1) ^ 4129 : (n << 1);
    }
    const uint16_t crc = (uint16_t)(~n & 0xFFFF);
    std::memcpy(blk + 62, &crc, 2);
    up[0x4000 - 64] = 0x3F;                       // bitmap: blocks 0 and 1 allocated (0 = used)
}

// ---------------------------------------------------------------------------
// syscall plumbing: each vector points at a stub address the CPU backends trap.
constexpr uint32_t kHleBase = 0x8C001000;
enum { HLE_SYSINFO = 0, HLE_FONT, HLE_FLASH, HLE_GD, HLE_GD2, HLE_MISC, HLE_COUNT };

bool bios_is_hle(uint32_t pc) {
    return (pc & 0x1FFFFF00) == (kHleBase & 0x1FFFFF00) && ((pc - kHleBase) & 0x1FFFFFFF) < HLE_COUNT * 16;
}

void card_note_disc_read();
static uint32_t gdReq = 0, gdLastDone = 0, gdLastBytes = 0;

static void gd_command(Sh4Ctx* c, uint32_t cmd, uint32_t params) {
    uint32_t p[4] = {R32(params), R32(params + 4), R32(params + 8), R32(params + 12)};
    gdLastBytes = 0;
    switch (cmd) {
        case 0x10:   // PIOREAD
        case 0x11: { // DMAREAD: params = {fad, count, buffer, unknown}
            uint32_t lba = p[0] - 150, count = p[1], dst = p[2];
            card_note_disc_read();
            std::vector<uint8_t> buf(count * 2048);
            disc_read(lba, count, buf.data());
            for (uint32_t i = 0; i < buf.size(); i += 4) {
                uint32_t v;
                std::memcpy(&v, &buf[i], 4);
                W32(dst + i, v);
            }
            if (g_discDataArrived) g_discDataArrived(dst, static_cast<uint32_t>(buf.size()));
            gdLastBytes = count * 2048;
            LOGM("gd: read lba=%u count=%u -> %08x", lba, count, dst);
            break;
        }
        case 0x13: { // GETTOC2: params = {area, buffer}
            uint32_t area = p[0], dst = p[1];
            for (int i = 0; i < 102; ++i) W32(dst + i * 4, 0xFFFFFFFF);
            if (area == 1) {
                W32(dst + 2 * 4, 0x41000000u | (45000 + 150));            // track 3: data
                W32(dst + 99 * 4, 0x41000000u | (3u << 16));              // first track
                W32(dst + 100 * 4, 0x41000000u | (3u << 16));             // last track
                W32(dst + 101 * 4, 0x41000000u | (549150));               // lead-out
            } else {
                W32(dst + 0 * 4, 0x41000000u | 150);
                W32(dst + 1 * 4, 0x01000000u | (11702 + 150));
                W32(dst + 99 * 4, 0x41000000u | (1u << 16));
                W32(dst + 100 * 4, 0x01000000u | (2u << 16));
                W32(dst + 101 * 4, 0x01000000u | (44990 + 150));
            }
            gdLastBytes = 408;
            break;
        }
        case 0x12:   // GETTOC (CD) - same layout as area 0
            for (int i = 0; i < 102; ++i) W32(p[1] + i * 4, 0xFFFFFFFF);
            break;
        case 0x18:
        case 0x16:
        case 0x17:
        case 0x1B:
        case 0x21:
        case 0x14:
        case 0x15: break;   // init / pause / release / seek / stop / play: accepted, no audio yet
        case 0x22:   // GETSCD
            for (int i = 0; i < 25; ++i) W8(p[2] + i, 0);
            W8(p[2] + 1, 0x15);   // audio status: no status
            break;
        case 0x23:   // GETSES
            break;
        case 0x28: { // GET_VERS: version string into params[0]
            const char* ver = "GDC Version 1.10 1999-03-31";
            uint32_t dst = p[0], n = (uint32_t)std::strlen(ver);
            for (uint32_t i = 0; i < n; ++i) W8(dst + i, (uint8_t)ver[i]);
            W8(dst + n, 2);
            gdLastBytes = n + 1;
            break;
        }
        case 0x1D: break;   // NOP
        case 0x1E: {        // REQ_MODE: params = {offset?, size, buffer}
            for (uint32_t i = 0; i < 32; ++i) W8(p[2] + i, 0);
            break;
        }
        case 0x1F: break;   // SET_MODE
        case 0x24: {        // REQ_STAT
            for (uint32_t i = 0; i < 10; ++i) W8(p[2] + i, 0);
            break;
        }
        default: note_unhandled("gdcmd", cmd, params, 4, true);
    }
    (void)c;
}

static void hle_gd(Sh4Ctx* c) {
    const uint32_t fn = c->r[7];
    if (c->r[6] == 0xFFFFFFFF) {           // MISC sub-functions of the GD vector
        c->r[0] = 0;
        return;
    }
    switch (fn) {
        case 0:   // SEND_COMMAND(cmd, params) -> request id
            ++gdReq;
            LOGI("[gd] cmd %u params %08x %08x %08x %08x", c->r[4], R32(c->r[5]), R32(c->r[5] + 4), R32(c->r[5] + 8),
                 R32(c->r[5] + 12));
            gd_command(c, c->r[4], c->r[5]);
            gdLastDone = gdReq;
            c->r[0] = gdReq;
            break;
        case 1: { // CHECK_COMMAND(id, status[4])
            uint32_t st = c->r[5];
            if (g_logLevel >= 3) std::fprintf(stderr, "[gd] check id=%u last=%u\n", c->r[4], gdLastDone);
            if (c->r[4] == gdLastDone) {
                W32(st, 0);
                W32(st + 4, 0);
                W32(st + 8, gdLastBytes);
                W32(st + 12, 0);
                c->r[0] = 2;
            } else {
                W32(st, 0);
                W32(st + 4, 0);
                W32(st + 8, 0);
                W32(st + 12, 0);
                c->r[0] = 0;
            }
            break;
        }
        case 2:
        case 3:
        case 9: c->r[0] = 0; break;           // MAIN / INIT / RESET
        case 4:   // CHECK_DRIVE(params[2]) : status, disc type
        // Drive is spun up and idle after reads: PAUSE (1), GD-ROM disc (0x80).
            W32(c->r[4], 1);
            W32(c->r[4] + 4, 0x80);
            c->r[0] = 0;
            break;
        case 5: c->r[0] = 0; break;                            // G1 DMA end callback register
        case 8: c->r[0] = 0; break;                            // ABORT
        case 10:  // SECTOR_MODE(params[4])
            if (R32(c->r[4]) == 1) {
                W32(c->r[4] + 4, 0);
                W32(c->r[4] + 8, 0x2000);
                W32(c->r[4] + 12, 2048);
            }
            c->r[0] = 0;
            break;
        default: note_unhandled("gdfn", fn, c->r[4], 4, true); c->r[0] = 0;
    }
}

static void hle_sysinfo(Sh4Ctx* c) {
    switch (c->r[7]) {
        case 0:
            for (int i = 0; i < 8; ++i) W8(0x8C000068 + i, g_flash[0x1A056 + i]);
            for (int i = 0; i < 5; ++i) W8(0x8C000068 + 8 + i, g_flash[0x1A000 + i]);
            c->r[0] = 0;
            break;
        case 2: c->r[0] = 704; break;
        case 3: c->r[0] = 0x8C000068; break;
        default: note_unhandled("sysinfo", c->r[7], 0, 4, true); c->r[0] = 0;
    }
}

static void hle_flash(Sh4Ctx* c) {
    static const uint32_t part[5][2] = {
        {0x1A000, 0x2000}, {0x18000, 0x2000}, {0x1C000, 0x4000}, {0x10000, 0x8000}, {0x00000, 0x10000}};
    switch (c->r[7]) {
        case 0: {  // INFO(partition, out[2])
            uint32_t pn = c->r[4];
            if (pn > 4) {
                c->r[0] = (uint32_t)-1;
                break;
            }
            W32(c->r[5], part[pn][0]);
            W32(c->r[5] + 4, part[pn][1]);
            c->r[0] = 0;
            break;
        }
        case 1: {  // READ(offset, dst, size)
            uint32_t off = c->r[4], dst = c->r[5], n = c->r[6];
            for (uint32_t i = 0; i < n && off + i < sizeof g_flash; ++i) W8(dst + i, g_flash[off + i]);
            c->r[0] = 0;
            break;
        }
        case 2: {  // WRITE(offset, src, size) -> bytes written
            uint32_t off = c->r[4], src = c->r[5], n = c->r[6];
            for (uint32_t i = 0; i < n && off + i < sizeof g_flash; ++i) g_flash[off + i] &= R8(src + i);
            c->r[0] = n;
            break;
        }
        case 3: {  // DELETE(offset): erase that partition
            for (auto& pp : part)
                if (c->r[4] == pp[0]) std::memset(g_flash + pp[0], 0xFF, pp[1]);
            c->r[0] = 0;
            break;
        }
        default: note_unhandled("flash", c->r[7], 0, 4, true); c->r[0] = (uint32_t)-1;
    }
}

static void hle_misc(Sh4Ctx* c) {
    switch (c->r[4]) {
        case 0: c->r[0] = 0; break;              // init
        case 1:
            LOGI("game requested exit to BIOS (pr=%08x)", c->pr);
            g_quit = true;
            c->r[0] = 0;
            break;
        default: note_unhandled("misc", c->r[4], 0, 4, true); c->r[0] = 0;
    }
}

void bios_call(Sh4Ctx* c, uint32_t pc) {
    trial_must_not("calls the BIOS");
    ++g_hwAccesses;
    ++g_hwOpaqueAccesses;   // BIOS state lives outside game memory: not replayable by the rewrite checker
    const int id = (int)(((pc - kHleBase) & 0x1FFFFFFF) / 16);
    if (g_logLevel >= 3 || (g_logLevel >= 1 && !(id == HLE_GD && (c->r[7] == 1 || c->r[7] == 2))))
        std::fprintf(stderr, "[bios] vec=%d r4=%08x r5=%08x r6=%08x r7=%08x pr=%08x\n", id, c->r[4], c->r[5], c->r[6],
                     c->r[7], c->pr);
    switch (id) {
        case HLE_SYSINFO: hle_sysinfo(c); break;
        case HLE_FONT: c->r[0] = (c->r[1] == 0) ? 0x8C100000u - 0x40000u : 0; break;
        case HLE_FLASH: hle_flash(c); break;
        case HLE_GD:
        case HLE_GD2: hle_gd(c); break;
        case HLE_MISC: hle_misc(c); break;
    }
}

void bios_install(Sh4Ctx* c) {
    flash_init();
    std::memset(g_ram, 0, 0x10000);
    const uint32_t vec[HLE_COUNT] = {0x8C0000B0, 0x8C0000B4, 0x8C0000B8, 0x8C0000BC, 0x8C0000C0, 0x8C0000E0};
    for (int i = 0; i < HLE_COUNT; ++i) {
        W32(vec[i], kHleBase + i * 16);
        W16(kHleBase + i * 16, 0x000B);      // rts; nop  (never executed by the backends)
        W16(kHleBase + i * 16 + 2, 0x0009);
    }
    // The boot ROM copies the console ID + factory settings into system RAM.
    for (int i = 0; i < 8; ++i) W8(0x8C000068 + i, g_flash[0x1A056 + i]);
    for (int i = 0; i < 5; ++i) W8(0x8C000070 + i, g_flash[0x1A000 + i]);
    // Post-boot register state as left by the real BIOS (from a hardware dump).
    std::memset(c, 0, sizeof *c);
    c->r[15] = 0x8D000000;
    c->gbr = 0x8C000000;
    c->ssr = 0x40000001;
    c->spc = 0x8C000776;
    c->sgr = 0x8D000000;
    c->dbr = 0x8C000010;
    c->vbr = 0x8C000000;
    c->pr = 0xAC00043C;
    c->sr_rest = 0x400000F0 & ~1u;
    c->t = 1;
    c->fpscr = 0x00040001;
}

}  // namespace vs2
