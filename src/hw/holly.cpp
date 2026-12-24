// Holly (system bus, G1/G2, PVR registers, TA FIFO) + AICA stub + video timing.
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
// The controllers on ports A and B (the game reads no others); the memory card is in A's.
PadState g_pads[2] = {{true}, {false}};

// The controllers and the card answer a frame's requests this long after they were sent (src/game/input/device_bus.cpp).
void schedule_device_answers() { schedule_nrm(20000, 12); }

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
            if (const uint32_t bytes = ta_send_list(src + i)) {
                i += bytes - 32;
                continue;
            }
            uint8_t blk[32];
            for (int k = 0; k < 8; ++k) {
                uint32_t v = R32(src + i + k * 4);
                std::memcpy(blk + k * 4, &v, 4);
            }
            ta_write_block(blk);
        }
    } else if (dst >= 0x11000000 && dst < 0x12000000) {
        // Texels: the renderer took them from the game's memory when it loaded the texture (render/texture_uploads.h).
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
        // The game polls this register waiting for a scanline. When it reads it again and no time has passed, time goes
        // on to the next line (the poll still observes every line).
            static uint64_t lastPoll = 0;
            if (g_cpu.cycles == lastPoll) {
                trial_must_not("waits");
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

void pvr_write_palette(const uint8_t* words) {
    uint32_t* const palette = &PVR(reg::kPvrPaletteRam);
    constexpr size_t kBytes = reg::kPvrEnd - reg::kPvrPaletteRam;
    if (std::memcmp(palette, words, kBytes) == 0) return;
    std::memcpy(palette, words, kBytes);
    ++g_paletteEpoch;
}

void pvr_write(uint32_t a, uint32_t v) {
    a &= ~3u;
    if (a == reg::kPvrId || a == reg::kPvrRevision || a == reg::kPvrSpgStatus) return;
    if ((a == reg::kPvrPaletteControl || (a >= reg::kPvrPaletteRam && a < reg::kPvrEnd)) && PVR(a) != v)
        ++g_paletteEpoch;   // palette format / entries
    PVR(a) = v;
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
