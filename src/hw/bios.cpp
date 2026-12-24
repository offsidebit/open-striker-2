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

void card_note_disc_read();

void disc_read_to_memory(uint32_t sector, uint32_t count, uint32_t address) {
    card_note_disc_read();
    const uint32_t bytes = count * 2048, offset = address & 0xFFFFFF;
    if ((address & 0x1C000000) != 0x0C000000 || offset + bytes > 0x1000000) {
        LOGI("disc: read to %08x, outside the game's memory", address);
        return;
    }
    disc_read(sector, count, g_ram + offset);
    if (g_discDataArrived) g_discDataArrived(address, bytes);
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
    if (g_logLevel >= 3 || (g_logLevel >= 1))
        std::fprintf(stderr, "[bios] vec=%d r4=%08x r5=%08x r6=%08x r7=%08x pr=%08x\n", id, c->r[4], c->r[5], c->r[6],
                     c->r[7], c->pr);
    switch (id) {
        case HLE_SYSINFO: hle_sysinfo(c); break;
        case HLE_FONT: c->r[0] = (c->r[1] == 0) ? 0x8C100000u - 0x40000u : 0; break;
        case HLE_FLASH: hle_flash(c); break;
        case HLE_GD:      // the disc's calls: only the game's own library, replaced by disc_files.cpp, made them
        case HLE_GD2: c->r[0] = 0; break;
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
