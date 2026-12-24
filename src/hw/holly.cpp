// Holly (system bus, Maple, G1/G2, PVR registers, TA FIFO) + AICA stub + video timing.
#include <algorithm>
#include <string>
#include <ctime>
#include <map>
#include <vector>
#include "dc.h"
#include "registers.h"
#include "ta.h"

namespace vs2 {

uint32_t dmac_ch2_take(uint32_t* src);
void dmac_ch2_done(uint32_t bytes);

uint64_t g_frames = 0;
bool g_quit = false;

static uint32_t sb[(reg::kSystemBusEnd - reg::kSystemBusBegin) / 4];
static uint32_t pvr[0x2000 / 4];           // PVR core registers from reg::kPvrBegin (palette RAM included)
#define SB(a) sb[((a) - reg::kSystemBusBegin) >> 2]
#define PVR(a) pvr[((a) - reg::kPvrBegin) >> 2]

static uint32_t ISTNRM = 0, ISTEXT = 0, ISTERR = 0;

void holly_raise_nrm(int bit) {
    ISTNRM |= 1u << bit;
    g_cpu.pendingIrq = 1;
}
void holly_raise_ext(int bit) {
    ISTEXT |= 1u << bit;
    g_cpu.pendingIrq = 1;
}
void holly_clear_ext(int bit) { ISTEXT &= ~(1u << bit); }

int holly_irl_level(uint32_t* intevt) {
    const uint32_t nrm = ISTNRM, ext = ISTEXT, err = ISTERR;
    auto hit = [&](uint32_t base) { return (nrm & SB(base)) || (ext & SB(base + 4)) || (err & SB(base + 8)); };
    if (hit(reg::kSbIml6Nrm)) {
        *intevt = 0x320;
        return 6;
    }
    if (hit(reg::kSbIml4Nrm)) {
        *intevt = 0x360;
        return 4;
    }
    if (hit(reg::kSbIml2Nrm)) {
        *intevt = 0x3A0;
        return 2;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// scheduler for delayed completion events
struct Ev {
    uint64_t at;
    int nrmBit;
};
static std::vector<Ev> g_events;
static void schedule_nrm(uint64_t delay, int bit) { g_events.push_back({g_cpu.cycles + delay, bit}); }

// ---------------------------------------------------------------------------
// video timing
static uint64_t frameStart = 0;
static int lastLine = 0;

static uint32_t lines_per_frame() {
    uint32_t v = (PVR(reg::kPvrSpgLoad) >> 16) & 0x3FF;
    return v ? v + 1 : 525;
}
static uint32_t cur_line() {
    uint64_t inFrame = g_cpu.cycles - frameStart;
    return (uint32_t)(inFrame * lines_per_frame() / kCyclesPerFrame);
}

void frontend_vblank();   // frontend: present + poll input

void hw_advance(uint64_t) {
    // scheduled events
    if (!g_events.empty()) {
        for (size_t i = 0; i < g_events.size();) {
            if (g_events[i].at <= g_cpu.cycles) {
                holly_raise_nrm(g_events[i].nrmBit);
                g_events[i] = g_events.back();
                g_events.pop_back();
            } else
                ++i;
        }
    }
    while (g_cpu.cycles - frameStart >= kCyclesPerFrame) {
        frameStart += kCyclesPerFrame;
        lastLine = 0;
    }
    const int line = (int)cur_line();
    if (line != lastLine) {
        const int vin = PVR(reg::kPvrSpgVblankInt) & 0x3FF, vout = (PVR(reg::kPvrSpgVblankInt) >> 16) & 0x3FF;
        auto crossed = [&](int l) { return lastLine < l && line >= l; };
        if (crossed(vin) || (vin == 0 && lastLine > line)) {
            holly_raise_nrm(3);
            ++g_frames;
            {
                if (g_callLog) std::fprintf(g_callLog, "### FRAME %llu\n", (unsigned long long)g_frames);
            }
            frontend_vblank();
        }
        if (crossed(vout)) holly_raise_nrm(4);
        lastLine = line;
    }
    tmu_update();
    aica_advance();
}

// The game is waiting and has nothing else to do: move time forward to the next
// point where hardware state can change (the next scanline or a scheduled
// completion event) instead of spinning through it. A wait that only an
// interrupt ends (`interruptsOnly`) skips the scanlines that cannot raise one:
// all but the vertical blank's start and end, unless a request is already
// waiting or another device could make one.
void hw_idle(bool interruptsOnly) {
    trial_must_not("waits");
    const uint64_t lpf = lines_per_frame();
    const uint64_t line = (g_cpu.cycles - frameStart) * lpf / kCyclesPerFrame;
    uint64_t nextLine = line + 1;
    uint32_t intevt;
    if (interruptsOnly && !tmu_interrupts() && !aica_interrupts() && irq_pending_level(&intevt) == 0) {
        nextLine = std::max(nextLine, lpf);
        for (const uint64_t l : {PVR(reg::kPvrSpgVblankInt) & 0x3FF, (PVR(reg::kPvrSpgVblankInt) >> 16) & 0x3FF})
            if (l > line) nextLine = std::min(nextLine, l);
    }
    uint64_t next = frameStart + (nextLine * kCyclesPerFrame + lpf - 1) / lpf;
    for (const Ev& e : g_events) next = std::min(next, e.at);
    if (next > g_cpu.cycles) g_cpu.cycles = next;
    hw_advance(0);
    g_irqWindow = true;
    g_cpu.pendingIrq = 1;
}

// ---------------------------------------------------------------------------
// Maple: controllers on ports A and B (the game reads no others); the memory card is in A's
PadState g_pads[2] = {{true}, {false}};
extern uint64_t g_cardScanFrame;
extern bool g_cardDone;
extern uint64_t g_cardDoneFrame;
extern bool g_cardFinished;
// Buttons the card autopilot presses this frame (A, then Left: grid -> dialog -> YES -> confirm).
uint32_t card_autopilot_buttons() {
    if (g_cardDone) {
        if (g_cardFinished || g_frames > g_cardDoneFrame + 1200) {
            g_cardFinished = true;
            return 0;
        }
        return ((g_frames - g_cardDoneFrame) % 40) >= 30 && ((g_frames - g_cardDoneFrame) % 40) < 34 ? 1u << 2 : 0;
    }
    if (!g_cardScanFrame || g_frames < g_cardScanFrame + 60) return 0;
    if (g_frames > g_cardScanFrame + 6000) {
        g_cardDone = true;
        return 0;
    }
    const uint64_t ph = (g_frames - g_cardScanFrame) % 40;
    if (ph < 4) return 1u << 2;          // A
    if (ph >= 20 && ph < 24) return 1u << 6;   // Left
    return 0;
}      // active-low DC button mask

// --- VMU (port A, slot 1): storage + LCD + clock, backed by a 128 KB file ----
static uint8_t g_vmu[128 * 1024];
static bool g_vmuLoaded = false, g_vmuDirty = false;
std::string g_vmuPath;

static void vmu_format() {
    std::memset(g_vmu, 0, sizeof g_vmu);
    uint8_t* root = g_vmu + 255 * 512;
    std::memset(root, 0x55, 16);
    root[0x10] = 1;
    root[0x11] = 0xFF;
    root[0x12] = 0xFF;
    root[0x13] = 0xFF;
    root[0x14] = 0x64;
    const uint8_t ts[8] = {0x20, 0x26, 0x11, 0x18, 0x12, 0x00, 0x00, 0x03};
    std::memcpy(root + 0x30, ts, 8);
    auto w16 = [&](uint8_t* p, uint16_t v) {
        p[0] = v & 0xFF;
        p[1] = v >> 8;
    };
    // 0x40..0x57 is what GET MEDIA INFO returns (layout of a factory-formatted card).
    const uint8_t mi[24] = {0xff, 0, 0, 0, 0xff, 0, 0xfe, 0, 1, 0, 0xfd, 0,
                            0x0d, 0, 0, 0, 0xc8, 0, 0x1f, 0, 0, 0, 0x80, 0};
    std::memcpy(root + 0x40, mi, 24);
    uint8_t* fat = g_vmu + 254 * 512;
    for (int b = 0; b < 256; ++b) w16(fat + b * 2, 0xFFFC);     // free
    w16(fat + 255 * 2, 0xFFFA);
    w16(fat + 254 * 2, 0xFFFA);
    for (int b = 253; b > 241; --b) w16(fat + b * 2, (uint16_t)(b - 1));
    w16(fat + 241 * 2, 0xFFFA);
}
static void vmu_load() {
    if (g_vmuLoaded) return;
    g_vmuLoaded = true;
    if (FILE* f = g_vmuPath.empty() ? nullptr : std::fopen(g_vmuPath.c_str(), "rb")) {
        size_t n = std::fread(g_vmu, 1, sizeof g_vmu, f);
        std::fclose(f);
        if (n == sizeof g_vmu) return;
    }
    vmu_format();
    g_vmuDirty = true;
}
void vmu_flush() {
    if (!g_vmuDirty || g_vmuPath.empty()) return;
    if (FILE* f = std::fopen(g_vmuPath.c_str(), "wb")) {
        std::fwrite(g_vmu, 1, sizeof g_vmu, f);
        std::fclose(f);
        g_vmuDirty = false;
    }
}

static void maple_write_str(uint32_t& o, const char* s, int n) {
    for (int i = 0; i < n; ++i) W8(o++, (uint8_t)s[i]);
}

static void maple_write_devinfo(uint32_t& o) {
    W32(o, 0x01000000);
    o += 4;  // function: controller
    W32(o, 0xFE060F00);
    o += 4;
    W32(o, 0);
    o += 4;
    W32(o, 0);
    o += 4;
    W8(o++, 0xFF);
    W8(o++, 0);  // region, connection direction
    maple_write_str(o, "Dreamcast Controller          ", 30);
    maple_write_str(o, "Produced By or Under License From SEGA ENTERPRISES,LTD.     ", 60);
    W16(o, 0x01AE);
    o += 2;
    W16(o, 0x01F4);
    o += 2;
}
static void vmu_write_devinfo(uint32_t& o) {
    W32(o, 0x0E000000);
    o += 4;  // storage | LCD | clock
    W32(o, 0x403F7E7E);
    o += 4;
    W32(o, 0x00100500);
    o += 4;
    W32(o, 0x00410F00);
    o += 4;
    W8(o++, 0xFF);
    W8(o++, 0);
    maple_write_str(o, "Visual Memory                 ", 30);
    maple_write_str(o, "Produced By or Under License From SEGA ENTERPRISES,LTD.     ", 60);
    W16(o, 0x007C);
    o += 2;
    W16(o, 0x0082);
    o += 2;
}

// Returns the response frame (header + payload) for a VMU command.
// Card autopilot (native save UX): from the boot-time card scan until the game
// loads or creates its save, answer the memory-card screens automatically.
uint64_t g_cardScanFrame = 0;
bool g_cardDone = getenv("VS2_CARD_UI") != nullptr;
uint64_t g_cardDoneFrame = 0;     // phase 2: dismiss the confirmation message
bool g_cardFinished = getenv("VS2_CARD_UI") != nullptr;
void card_note_disc_read() {             // the next scene is loading: hand control back
    if (g_cardDone && !g_cardFinished && g_cardDoneFrame && g_frames > g_cardDoneFrame + 30) g_cardFinished = true;
}

static void vmu_command(uint32_t cmd, uint32_t src, uint32_t data, uint32_t words, uint32_t& o) {
    vmu_load();
    if (!g_cardDone && words > 1 && R32(data) == 0x02000000) {
        const uint32_t blk = __builtin_bswap32(R32(data + 4)) & 0xFFFF;
        if (cmd == 11 && blk >= 241 && !g_cardScanFrame) g_cardScanFrame = g_frames;
        if ((cmd == 11 && blk < 241) || cmd == 12) {
            g_cardDone = true;
            g_cardDoneFrame = g_frames;
            LOGI("[card] save %s on VMU A1 (%s)", cmd == 12 ? "created" : "loaded", g_vmuPath.c_str());
        }
    }
    const uint32_t me = 0x01;
    auto hdr = [&](uint32_t code, uint32_t nwords) {
        W32(o, code | (src << 8) | (me << 16) | (nwords << 24));
        o += 4;
    };
    const uint32_t func = words ? R32(data) : 0;
    switch (cmd) {
        case 1:
        case 2:
            hdr(5, 28);
            vmu_write_devinfo(o);
            return;
        case 3:
        case 4: hdr(7, 0); return;
        case 10: {   // GET MEDIA INFO
            if (func != 0x02000000) {
                hdr(7, 0);
                return;
            }
            hdr(8, 7);
            W32(o, 0x02000000);
            o += 4;
            for (int i = 0; i < 24; i += 4) {
                uint32_t v;
                std::memcpy(&v, g_vmu + 255 * 512 + 0x40 + i, 4);
                W32(o, v);
                o += 4;
            }
            return;
        }
        case 11: {   // BLOCK READ
            const uint32_t loc = R32(data + 4);
            const uint32_t sw = __builtin_bswap32(loc), block = sw & 0xFFFF;
            if (func != 0x02000000 || block > 255) {
                hdr(0xFC, 0);
                return;
            }  // file error
            hdr(8, 2 + 128);
            W32(o, 0x02000000);
            o += 4;
            W32(o, loc);
            o += 4;
            for (int i = 0; i < 512; i += 4) {
                uint32_t v;
                std::memcpy(&v, g_vmu + block * 512 + i, 4);
                W32(o, v);
                o += 4;
            }
            return;
        }
        case 12: {   // BLOCK WRITE (storage) / LCD write
            const uint32_t loc = R32(data + 4);
            const uint32_t sw = __builtin_bswap32(loc), block = sw & 0xFFFF, phase = (sw >> 16) & 0xFF;
            if (func == 0x02000000 && block <= 255) {
                const uint32_t bytes = (words - 2) * 4;
                for (uint32_t i = 0; i < bytes && phase * 128 + i < 512; i += 4) {
                    uint32_t v = R32(data + 8 + i);
                    std::memcpy(g_vmu + block * 512 + phase * 128 + i, &v, 4);
                }
                g_vmuDirty = true;
            }
            hdr(7, 0);
            return;
        }
        case 13:     // GET LAST ERROR (write commit)
            hdr(7, 0);
            vmu_flush();
            return;
        case 9: {    // GET CONDITION (clock/buttons)
            hdr(8, 2);
            W32(o, func);
            o += 4;
            W32(o, 0);
            o += 4;
            return;
        }
        default: note_unhandled("vmu", cmd, func, 4, true); hdr(0xFE, 0);   // function not supported
    }
}

void maple_dma(uint32_t table) {
    uint32_t a = table;
    for (int guard = 0; guard < 64; ++guard) {
        const uint32_t instr = R32(a), recv = R32(a + 4);
        const uint32_t frame = R32(a + 8);
        const uint32_t len = instr & 0xFF;            // words after the frame header
        const int port = (instr >> 16) & 3;
        const uint32_t cmd = frame & 0xFF, dst = (frame >> 8) & 0xFF, src = (frame >> 16) & 0xFF;
        const bool last = instr & 0x80000000u;
        const uint32_t pattern = (instr >> 8) & 7;
        if (pattern == 0) {
            const uint32_t unit = dst & 0x3F;
            static std::map<uint64_t, int> seen;
            if (g_logLevel >= 1 && seen[((uint64_t)port << 32) | (unit << 8) | cmd]++ < 3)
                std::fprintf(stderr, "[maple] port=%d unit=%02x cmd=%u len=%u w0=%08x w1=%08x\n", port, unit, cmd, len,
                             R32(a + 12), R32(a + 16));
            uint32_t o = recv;
            const bool present = port == 0 ? unit == 0x20 || unit == 0x01 : port == 1 && unit == 0x20 && g_pads[1].connected;
            // The controller's own address: its port, the controller bit, and the units plugged into it.
            const uint32_t self = port == 0 ? 0x21u : ((uint32_t)port << 6) | 0x20u;
            if (!present) {
                W32(o, 0xFFFFFFFF);
            } else if (unit == 0x01) {
                if (g_callLog)
                    std::fprintf(g_callLog, "### VMU cmd %u w1=%08x frame=%llu\n", cmd, len > 1 ? R32(a + 16) : 0,
                                 (unsigned long long)g_frames);
                vmu_command(cmd, src, a + 12, len, o);
            } else if (cmd == 1 || cmd == 2) {          // device request / all status
                W32(o, 5u | (src << 8) | (self << 16) | (28u << 24));
                o += 4;
                maple_write_devinfo(o);
            } else if (cmd == 9) {                      // get condition
                W32(o, 8u | (src << 8) | (self << 16) | (3u << 24));
                o += 4;
                W32(o, 0x01000000);
                o += 4;
                const PadState& pad = g_pads[port];
                W32(o, (pad.buttons & 0xFFFF) | ((uint32_t)pad.trigger[0] << 16) | ((uint32_t)pad.trigger[1] << 24));
                o += 4;
                W32(o, pad.axis[0] | (pad.axis[1] << 8) | (0x80u << 16) | (0x80u << 24));
                o += 4;
            } else if (cmd == 3 || cmd == 4) {          // reset / shutdown -> ack
                W32(o, 7u | (src << 8) | (self << 16));
                o += 4;
            } else {
                note_unhandled("maple", cmd, frame, 4, true);
                W32(o, 0xFE | (src << 8) | (self << 16));   // function not supported
            }
            a += 12 + len * 4;
        } else {
            a += 4;   // NOP / other patterns carry no frame
        }
        if (last) break;
    }
    schedule_nrm(20000, 12);
}

// ---------------------------------------------------------------------------
// Holly system-bus registers
uint32_t holly_read(uint32_t a, int size) {
    a &= ~3u;
    switch (a) {
        case reg::kSbIstNrm: return ISTNRM | (ISTEXT ? 1u << 30 : 0) | (ISTERR ? 1u << 31 : 0);
        case reg::kSbIstExt: return ISTEXT;
        case reg::kSbIstErr: return ISTERR;
        case reg::kSbFifoStatus: return 0;                        // SB_FFST: FIFOs empty
        case reg::kSbRevision: return 0x0B;                     // SB_SBREV
        case reg::kSbMapleDmaStart: return 0;                        // maple DMA idle
        case reg::kGdromAltStatus:
        case reg::kGdromStatus: return 0x50;    // GD status: DRDY|DSC, not busy
        case reg::kSbG2DmaStart0:
        case reg::kSbG2DmaStart1:
        case reg::kSbG2DmaStart2:
        case reg::kSbG2DmaStart3: return 0;   // G2 DMA idle
        case reg::kSbPvrDmaStart: return 0;                        // PVR DMA idle
        case reg::kSbC2dStart: return 0;                        // ch2 DMA idle
        case reg::kSbSortDmaStart: return 0;                        // sort DMA idle
    }
    if (a >= reg::kGdromBegin && a < reg::kGdromEnd) note_unhandled("gd", a, 0, size, false);
    return SB(a);
}

static void ch2_dma_start() {
    uint32_t src;
    dmac_ch2_take(&src);
    const uint32_t dst = SB(reg::kSbC2dDestination), len = SB(reg::kSbC2dLength);
    if (dst >= 0x10000000 && dst < 0x10800000) {
        for (uint32_t i = 0; i + 32 <= len; i += 32) {
            uint8_t blk[32];
            for (int k = 0; k < 8; ++k) {
                uint32_t v = R32(src + i + k * 4);
                std::memcpy(blk + k * 4, &v, 4);
            }
            if (const uint32_t covered = ta_dma_block(src + i, blk)) {
                i += (covered - 1) * 32;   // native parameters: nothing to send
                continue;
            }
            ta_write_block(blk);
        }
    } else if (dst >= 0x11000000 && dst < 0x12000000) {
        std::vector<uint8_t> tmp(len);
        for (uint32_t i = 0; i < len; ++i) tmp[i] = R8(src + i);
        ta_texture_write(dst, tmp.data(), len);
        SB(reg::kSbC2dDestination) = dst + len;
    } else {
        note_unhandled("ch2dst", dst, len, 4, true);
    }
    dmac_ch2_done(len);
    SB(reg::kSbC2dLength) = 0;
    schedule_nrm(2000, 19);
}

static void g2_dma_start(int ch) {
    const uint32_t base = reg::kSbG2DmaBase + ch * 0x20;
    const uint32_t aica = SB(base), sh = SB(base + 4), len = SB(base + 8) & 0x7FFFFFFF, dir = SB(base + 12);
    for (uint32_t i = 0; i < len; i += 4) {
        if (dir == 0)
            W32(aica + i, R32(sh + i));
        else
            W32(sh + i, R32(aica + i));
    }
    SB(base + 0x18) = 0;
    if (ch == 0) schedule_nrm(2000, 15);
}

static void pvr_dma_start() {
    const uint32_t vram = SB(reg::kSbPvrDmaPvrAddress), sh = SB(reg::kSbPvrDmaSysAddress),
                   len = SB(reg::kSbPvrDmaLength), dir = SB(reg::kSbPvrDmaDirection);
    for (uint32_t i = 0; i < len; i += 4) {
        if (dir == 0)
            W32(vram + i, R32(sh + i));
        else
            W32(sh + i, R32(vram + i));
    }
    schedule_nrm(2000, 11);
}

void holly_write(uint32_t a, uint32_t v, int size) {
    a &= ~3u;
    switch (a) {
        case reg::kSbIstNrm: ISTNRM &= ~v; return;            // write-1-to-clear
        case reg::kSbIstExt: return;                          // EXT is level-driven
        case reg::kSbIstErr: ISTERR &= ~v; return;
        case reg::kSbC2dStart:
            if (v & 1) ch2_dma_start();
            return;
        case reg::kSbSortDmaStart:
            if (v & 1) {
                SB(a) = 0;
                schedule_nrm(2000, 20);
                note_unhandled("sortdma", a, v, size, true);
            }
            return;
        case reg::kSbMapleDmaStart:
            if (v & 1) maple_dma(SB(reg::kSbMapleDmaAddress));
            return;
        case reg::kSbG2DmaStart0:
            if (v & 1) g2_dma_start(0);
            return;
        case reg::kSbG2DmaStart1:
            if (v & 1) g2_dma_start(1);
            return;
        case reg::kSbG2DmaStart2:
            if (v & 1) g2_dma_start(2);
            return;
        case reg::kSbG2DmaStart3:
            if (v & 1) g2_dma_start(3);
            return;
        case reg::kSbPvrDmaStart:
            if (v & 1) pvr_dma_start();
            return;
        case reg::kSbIml2Nrm:
        case reg::kSbIml2Ext:
        case reg::kSbIml2Err:
        case reg::kSbIml4Nrm:
        case reg::kSbIml4Ext:
        case reg::kSbIml4Err:
        case reg::kSbIml6Nrm:
        case reg::kSbIml6Ext:
        case reg::kSbIml6Err:
            LOGI("[iml] %08x = %08x (pc=%08x)", a, v, g_cpu.pc);
            SB(a) = v;
            irq_recheck();
            return;
    }
    if (a >= reg::kGdromBegin && a < reg::kGdromEnd) note_unhandled("gd", a, v, size, true);
    SB(a) = v;
}

// ---------------------------------------------------------------------------
// PVR registers
uint32_t pvr_reg(uint32_t a) { return PVR(a); }
uint32_t* pvr_regs() { return pvr; }

uint32_t pvr_read(uint32_t a) {
    a &= ~3u;
    switch (a) {
        case reg::kPvrId: return 0x17FD11DB;
        case reg::kPvrRevision: return 0x11;
        case reg::kPvrSpgStatus: {                                  // SPG_STATUS
        // Idle-loop fast-forward: the game busy-polls this register waiting for
        // a scanline. When it re-reads it back to back, skip to the next line
        // boundary instead of spinning (the poll still observes every line).
            static uint64_t lastPoll = 0;
            if (g_cpu.cycles - lastPoll < 400) {
                const uint64_t lineCycles = kCyclesPerFrame / lines_per_frame();
                const uint64_t inFrame = g_cpu.cycles - frameStart;
                const uint64_t next = frameStart + (inFrame / lineCycles + 1) * lineCycles;
                if (next > g_cpu.cycles) g_cpu.cycles = next;
                hw_advance(0);
                g_irqWindow = true;
                g_cpu.pendingIrq = 1;
            }
            lastPoll = g_cpu.cycles;
            uint32_t line = cur_line();
            const int vin = PVR(reg::kPvrSpgVblankInt) & 0x3FF, vout = (PVR(reg::kPvrSpgVblankInt) >> 16) & 0x3FF;
            bool vblank = vin > vout ? ((int)line >= vin || (int)line < vout) : ((int)line >= vin && (int)line < vout);
            return (line & 0x3FF) | (vblank ? (1u << 13) | (1u << 11) : 0);
        }
        case reg::kPvrTaNextOpb: return ta_next_opb();
        case reg::kPvrTaItpCurrent: return PVR(reg::kPvrTaIspBase);
    }
    return PVR(a);
}

void pvr_write(uint32_t a, uint32_t v) {
    a &= ~3u;
    if (a == reg::kPvrId || a == reg::kPvrRevision || a == reg::kPvrSpgStatus) return;
    PVR(a) = v;
    if (a == reg::kPvrPaletteControl || (a >= reg::kPvrPaletteRam && a < reg::kPvrEnd))
        ++g_texEpoch;   // palette format / entries
    switch (a) {
        case reg::kPvrStartRender:                                    // STARTRENDER
            pvr_start_render();
            schedule_nrm(100000, 2);
            schedule_nrm(100000, 1);
            schedule_nrm(100000, 0);
            break;
        case reg::kPvrTaListInit:                                    // TA_LIST_INIT
            if (v & 0x80000000u) ta_list_init(PVR(reg::kPvrTaIspBase), PVR(reg::kPvrTaObjectListBase));
            break;
        case reg::kPvrTaListContinue:                                    // TA_LIST_CONT
            if (v & 0x80000000u) ta_list_cont();
            break;
        case reg::kPvrSoftReset: break;                             // SOFTRESET
    }
}

}  // namespace vs2

namespace vs2 {
uint32_t holly_sb(uint32_t a) { return sb[((a)-reg::kSystemBusBegin) >> 2]; }
}  // namespace vs2
