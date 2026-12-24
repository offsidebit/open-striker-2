// Memory map and SH-4 on-chip peripherals (P4 area), store queues, DMAC, TMU, INTC.
#include <cstdlib>
#include <map>
#include <unordered_map>
#include <vector>
#include "dc.h"
#include "registers.h"

namespace vs2 {

Sh4Ctx g_cpu;
// Arrays, not allocations: their addresses are constants, so an access loads no pointer first, and one at a fixed address
// is a single instruction. Aligned for the kernel's 2 MB pages.
void (*g_discDataArrived)(uint32_t address, uint32_t bytes) = nullptr;
alignas(2u << 20) uint8_t g_ram[kRamSize + kMemoryMargin];
alignas(2u << 20) uint8_t g_vram[kVramSize + kMemoryMargin];
alignas(2u << 20) uint8_t g_aram[kAramSize + kMemoryMargin];
static uint8_t g_ocram[0x2000];
int g_logLevel = 1;

// ---------------------------------------------------------------------------
// unhandled-access census
struct Unh {
    uint64_t count = 0;
    uint32_t lastVal = 0;
    int size = 0;
    bool write = false;
    const char* kind = "";
};
static std::map<uint32_t, Unh> g_unh;
void note_unhandled(const char* kind, uint32_t addr, uint32_t val, int size, bool write) {
    Unh& u = g_unh[(addr & ~3u) | (write ? 1u : 0u)];
    if (u.count == 0 && g_logLevel >= 1)
        std::fprintf(stderr, "[unh] %s %s%d %08x = %08x (pc~%08x)\n", kind, write ? "W" : "R", size * 8, addr, val,
                     g_cpu.pc);
    ++u.count;
    u.lastVal = val;
    u.size = size;
    u.write = write;
    u.kind = kind;
}
void print_unhandled() {
    std::fprintf(stderr, "---- unhandled register accesses: %zu distinct ----\n", g_unh.size());
    for (auto& [a, u] : g_unh)
        std::fprintf(stderr, "  %-6s %s%-2d %08x  x%-8llu last=%08x\n", u.kind, u.write ? "W" : "R", u.size * 8,
                     a & ~1u, (unsigned long long)u.count, u.lastVal);
}

// ---------------------------------------------------------------------------
// VRAM: stored in 64-bit-path order. 32-bit path addresses interleave banks.
uint32_t vram32_to_64(uint32_t off32) {
    off32 &= 0x7FFFFF;
    return ((off32 & 0x3FFFFC) << 1) | ((off32 & 0x400000) ? 4 : 0) | (off32 & 3);
}

// ---------------------------------------------------------------------------
// on-chip registers
static std::unordered_map<uint32_t, uint32_t> g_p4;   // plain storage for P4 regs
uint32_t g_sq[2][8];
// Accesses that left main RAM (hardware registers, video/sound memory, store
// queue flushes); the rewrite checker uses the count to tell pure functions apart.
uint64_t g_hwAccesses = 0;
// Whether a device write just made an interrupt deliverable (the synchronised timing model's interrupt window
// opened, or a request is pending): such a write cannot be withheld in a replay.
static bool raises_interrupt(bool windowBefore, uint32_t pendingBefore) {
    if (g_irqWindow != windowBefore) return true;
    return g_cpu.pendingIrq != pendingBefore;
}
static bool interrupt_window() {
    return g_irqWindow;
}

// Support for the rewrite checker (src/game/rewrite_check.cpp), which runs a function twice. Hardware writes are
// write-only effects it can compare instead of repeating: while g_hwWriteLog is set every hardware write is
// appended to it (address, size, value; a store-queue block as address, 32 and its eight words), and while
// g_hwWritesSuppressed is set the write is logged but not performed. Reads and BIOS calls cannot be replayed;
// g_hwOpaqueAccesses counts them.
uint64_t g_hwOpaqueAccesses = 0;
std::vector<uint32_t>* g_hwWriteLog = nullptr;
bool g_hwWritesSuppressed = false;
// Bumped on every VRAM write and palette change: while it is unchanged, a
// texture the renderer validated at this epoch is still current.
uint64_t g_texEpoch = 1;
uint32_t g_vramPageGen[kVramSize / 4096];   // per-4 KB generation counters of texture memory
uint32_t g_qacr[2];   // store-queue address control (QACR0/1): CPU state the rewrite checker restores

struct Tmu {
    uint32_t tcor = 0xFFFFFFFF, tcnt = 0xFFFFFFFF, tcr = 0;
    double frac = 0;
};
static Tmu tmu[3];
static uint32_t TSTR = 0, TOCR = 0;
static uint64_t tmuLast = 0;
static uint32_t IPRA = 0, IPRB = 0, IPRC = 0, ICR = 0;
static uint32_t INTEVT = 0, EXPEVT = 0, TRA = 0;
static uint32_t PCTRA = 0, PDTRA = 0;
static uint32_t SAR[4], DAR[4], DMATCR[4], CHCR[4], DMAOR = 0;

// Timer counts per CPU cycle: the CPU runs at 200 MHz, the peripheral clock at 50 MHz, and the timer divides that again.
static double tmuRate(uint32_t tcr) {
    static const double rate[8] = {1 / 16.0,   1 / 64.0,   1 / 256.0,  1 / 1024.0,
                                   1 / 4096.0, 1 / 4096.0, 1 / 4096.0, 1 / 4096.0};
    return rate[tcr & 7];
}
void tmu_update() {
    uint64_t now = g_cpu.cycles;
    uint64_t dc = now - tmuLast;
    if (dc == 0) return;
    tmuLast = now;
    for (int i = 0; i < 3; ++i) {
        if (!(TSTR & (1u << i))) continue;
        Tmu& t = tmu[i];
        double ticks = (double)dc * tmuRate(t.tcr) + t.frac;
        uint64_t whole = (uint64_t)ticks;
        t.frac = ticks - (double)whole;
        if (whole == 0) continue;
        if (whole <= t.tcnt) {
            t.tcnt -= (uint32_t)whole;
            continue;
        }
        // underflow(s)
        uint64_t rem = whole - t.tcnt - 1;
        uint64_t period = (uint64_t)t.tcor + 1;
        t.tcnt = t.tcor - (uint32_t)(rem % period);
        t.tcr |= 0x100;    // UNF
        if (t.tcr & 0x20) g_cpu.pendingIrq = 1;
    }
}

bool tmu_interrupts() {
    for (int i = 0; i < 3; ++i)
        if ((TSTR & (1u << i)) && (tmu[i].tcr & 0x20)) return true;
    return false;
}

static uint32_t p4_read(uint32_t a, int size) {
    switch (a) {
        case reg::kSh4Tra: return TRA;
        case reg::kSh4Expevt: return EXPEVT;
        case reg::kSh4Intevt: return INTEVT;
        case reg::kSh4Qacr0: return g_qacr[0];
        case reg::kSh4Qacr1: return g_qacr[1];
        case reg::kSh4ProcessorVersion: return 0x040205C1;   // PVR (processor version) SH7750
        case reg::kSh4Pctra: return PCTRA;
        case reg::kSh4Pdtra: {
            // Cable detection (bits 9:8): 0 = VGA. Low bits per Chankast/Flycast logic.
            uint32_t v = 0;
            if ((PCTRA & 0xF) == 0x8 || (PCTRA & 0xF) == 0xB) v = 3;
            if ((PCTRA & 0xF) == 0xB && (PDTRA & 0xF) == 2)
                v = 0;
            else if ((PCTRA & 0xF) == 0xC && (PDTRA & 0xF) == 2)
                v = 3;
            return v | (0u << 8);
        }
        case reg::kSh4Rfcr: return 0x0011;    // RFCR: refresh counter (BIOS polls it)
        case reg::kSh4Icr: return ICR;
        case reg::kSh4Ipra: return IPRA;
        case reg::kSh4Iprb: return IPRB;
        case reg::kSh4Iprc: return IPRC;
        case reg::kSh4Tocr: return TOCR;
        case reg::kSh4Tstr: return TSTR;
        case reg::kSh4Dmaor: return DMAOR;
        case reg::kSh4Scfsr2: return 0x60;        // SCIF SCFSR2: TEND|TDFE
        case reg::kSh4Scfdr2: return 0;           // SCFDR2
    }
    if (a >= reg::kSh4TimerChannels && a < reg::kSh4TimerChannelsEnd) {
        tmu_update();
        int i = (a - reg::kSh4TimerChannels) / 12, r = (a - reg::kSh4TimerChannels) % 12;
        if (r == 0) return tmu[i].tcor;
        if (r == 4) return tmu[i].tcnt;
        return tmu[i].tcr;
    }
    if (a >= reg::kSh4DmacBase && a < reg::kSh4Dmaor) {
        int ch = (a >> 4) & 3, r = a & 0xF;
        return r == 0 ? SAR[ch] : r == 4 ? DAR[ch] : r == 8 ? DMATCR[ch] : CHCR[ch];
    }
    auto it = g_p4.find(a);
    if (it == g_p4.end()) note_unhandled("p4", a, 0, size, false);
    return it == g_p4.end() ? 0 : it->second;
}

static void p4_write(uint32_t a, uint32_t v, int size) {
    switch (a) {
        case reg::kSh4Tra: TRA = v; return;
        case reg::kSh4Expevt: EXPEVT = v; return;
        case reg::kSh4Intevt: INTEVT = v; return;
        case reg::kSh4Qacr0: g_qacr[0] = v; return;
        case reg::kSh4Qacr1: g_qacr[1] = v; return;
        case reg::kSh4Pctra: PCTRA = v; return;
        case reg::kSh4Pdtra: PDTRA = v; return;
        case reg::kSh4Icr: ICR = v; return;
        case reg::kSh4Ipra:
            IPRA = v & 0xFFFF;
            irq_recheck();
            return;
        case reg::kSh4Iprb:
            IPRB = v & 0xFFFF;
            irq_recheck();
            return;
        case reg::kSh4Iprc:
            IPRC = v & 0xFFFF;
            irq_recheck();
            return;
        case reg::kSh4Tocr: TOCR = v; return;
        case reg::kSh4Tstr:
            tmu_update();
            TSTR = v & 7;
            return;
        case reg::kSh4Dmaor: DMAOR = v; return;
        case reg::kSh4Scftdr2: std::fputc((int)(v & 0xFF), stderr); return;   // SCIF TX
    }
    if (a >= reg::kSh4TimerChannels && a < reg::kSh4TimerChannelsEnd) {
        tmu_update();
        int i = (a - reg::kSh4TimerChannels) / 12, r = (a - reg::kSh4TimerChannels) % 12;
        if (r == 0)
            tmu[i].tcor = v;
        else if (r == 4)
            tmu[i].tcnt = v;
        else {
            tmu[i].tcr = v & 0x3FF;
            irq_recheck();
        }
        return;
    }
    if (a >= reg::kSh4DmacBase && a < reg::kSh4Dmaor) {
        int ch = (a >> 4) & 3, r = a & 0xF;
        if (r == 0)
            SAR[ch] = v;
        else if (r == 4)
            DAR[ch] = v;
        else if (r == 8)
            DMATCR[ch] = v;
        else
            CHCR[ch] = v;
        return;
    }
    if ((a & 0xFFF00000) == reg::kSh4Sdmr) return;  // SDMR (SDRAM mode register)
    if (g_p4.find(a) == g_p4.end()) note_unhandled("p4", a, v, size, true);
    g_p4[a] = v;
}

// Channel-2 DMA (used by Holly for TA / texture uploads): source from DMAC SAR2.
uint32_t dmac_ch2_take(uint32_t* src) {
    *src = SAR[2];
    uint32_t len = DMATCR[2] * 32;
    return len;
}
void dmac_ch2_done(uint32_t bytes) {
    SAR[2] += bytes;
    DMATCR[2] = 0;
    CHCR[2] |= 2;   // TE
}

// ---------------------------------------------------------------------------
// interrupt controller
int irq_pending_level(uint32_t* intevt);   // holly part lives in holly.cpp
int holly_irl_level(uint32_t* intevt);

int irq_pending_level(uint32_t* intevt) {
    int best = 0;
    uint32_t ev = 0;
    int hl = holly_irl_level(&ev);
    if (hl > best) {
        best = hl;
        *intevt = ev;
    }
    tmu_update();
    const int tprio[3] = {(int)((IPRA >> 12) & 15), (int)((IPRA >> 8) & 15), (int)((IPRA >> 4) & 15)};
    for (int i = 0; i < 3; ++i) {
        if ((tmu[i].tcr & 0x120) == 0x120 && tprio[i] > best) {
            best = tprio[i];
            *intevt = 0x400 + 0x20 * i;
        }
    }
    return best;
}

void sh4_raise_exception(Sh4Ctx* c, uint32_t vector_offset, uint32_t intevt, uint32_t resumePc) {
    INTEVT = intevt;
    static int nlog = 0;
    if (nlog < 20 && g_logLevel >= 1) {
        ++nlog;
        std::fprintf(stderr, "[irq] intevt=%03x vec=%08x from pc=%08x sr=%08x\n", intevt, c->vbr + vector_offset,
                     resumePc, get_sr(c));
    }
    c->spc = resumePc;
    c->ssr = get_sr(c);
    c->sgr = c->r[15];
    set_sr(c, get_sr(c) | SR_MD | SR_RB | SR_BL);
    c->pc = c->vbr + vector_offset;
}

// ---------------------------------------------------------------------------
// store queues
// A flush is not counted as a hardware access: it costs no emulated time, and the rewrite checker compares what
// reaches the tile accelerator or memory (g_hwWriteLog, RAM), not how it got there - a native emitter hands the
// same parameters to the TA without going through the store queues.
void mem_sq_flush(uint32_t a) {
    const int q = (a >> 5) & 1;
    const uint32_t dst = ((g_qacr[q] & 0x1C) << 24) | (a & 0x03FFFFE0);
    const uint8_t* src = (const uint8_t*)g_sq[q];
    const bool toTileAccelerator = dst >= 0x10000000 && dst < 0x10800000;
    const bool toTextureMemory = dst >= 0x11000000 && dst < 0x12000000;
    if (toTileAccelerator || toTextureMemory) {
        if (g_hwWriteLog) {
            g_hwWriteLog->push_back(dst);
            g_hwWriteLog->push_back(32);
            g_hwWriteLog->insert(g_hwWriteLog->end(), g_sq[q], g_sq[q] + 8);
        }
        if (g_hwWritesSuppressed) return;
        // As in write_any: a block that changes what the CPU sees at once (it completes a list and raises the
        // interrupt) cannot be withheld in a replay.
        const bool windowBefore = interrupt_window();
        const auto pendingBefore = g_cpu.pendingIrq;
        if (toTileAccelerator)
            ta_write_block(src);
        else
            ta_texture_write(dst, src, 32);
        if (raises_interrupt(windowBefore, pendingBefore)) ++g_hwOpaqueAccesses;
        return;
    }
    // Anywhere else: eight ordinary writes (main RAM, or hardware through the slow path, which logs them).
    for (int i = 0; i < 8; ++i) W32(dst + i * 4, g_sq[q][i]);
}

// ---------------------------------------------------------------------------
// slow-path memory
template <typename T>
static inline T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
template <typename T>
static inline void wr(uint8_t* p, T v) {
    std::memcpy(p, &v, sizeof v);
}

// Synchronised timing: every access to hardware (anything outside main RAM)
// costs a fixed amount of emulated time, so polling loops make progress.
constexpr uint64_t kHwAccessCycles = 64;
#define HW_ACCESS_COST() (++g_hwAccesses, g_cpu.cycles += kHwAccessCycles)
// Set by the rewrite checker (VS2_TRACE_HW_IN): log every hardware access while a rewrite is replayed.
bool g_traceHw = false;
static uint32_t read_any(uint32_t a, int size) {
    HW_ACCESS_COST();
    ++g_hwOpaqueAccesses;
    if (g_traceHw) std::fprintf(stderr, "[hwtrace] read%d %08x\n", size, a);
    if (a >= 0xE0000000) {
        if (a >= reg::kSh4P4Begin) return p4_read(a, size);
        if (a < 0xE4000000) return g_sq[(a >> 5) & 1][(a >> 2) & 7];
        if (a >= 0xF0000000) return 0;                // cache / TLB arrays
        note_unhandled("p4x", a, 0, size, false);
        return 0;
    }
    if ((a & 0xFC000000) == 0x7C000000) {           // operand cache RAM
        uint8_t* p = g_ocram + (a & 0x1FFF);
        return size == 1 ? *p : size == 2 ? rd<uint16_t>(p) : rd<uint32_t>(p);
    }
    const uint32_t p = a & 0x1FFFFFFF;
    if (p >= 0x04000000 && p < 0x05000000) {        // VRAM 64-bit path
        uint8_t* q = g_vram + (p & 0x7FFFFF);
        return size == 1 ? *q : size == 2 ? rd<uint16_t>(q) : rd<uint32_t>(q);
    }
    if (p >= 0x05000000 && p < 0x06000000) {        // VRAM 32-bit path
        uint8_t* q = g_vram + vram32_to_64(p);
        return size == 1 ? *q : size == 2 ? rd<uint16_t>(q) : rd<uint32_t>(q);
    }
    if (p >= 0x00800000 && p < 0x00A00000) {        // AICA sound RAM
        aica_aram_access(p & 0x1FFFFF);
        uint8_t* q = g_aram + (p & 0x1FFFFF);
        return size == 1 ? *q : size == 2 ? rd<uint16_t>(q) : rd<uint32_t>(q);
    }
    if (p >= reg::kSystemBusBegin && p < reg::kSystemBusEnd) return holly_read(p, size);
    if (p >= reg::kPvrBegin && p < reg::kPvrEnd) return pvr_read(p);
    if (p >= reg::kAicaRegisters && p < reg::kAicaEnd) return aica_read(p, size);
    if (p < 0x00200000) return 0;                    // boot ROM (not present)
    if (p >= 0x00200000 && p < 0x00220000) return 0xFFFFFFFFu >> (32 - 8 * size);   // flash: erased
    note_unhandled("mem", a, 0, size, false);
    return 0;
}

static void write_device(uint32_t a, uint32_t v, int size);
static void write_any(uint32_t a, uint32_t v, int size) {
    HW_ACCESS_COST();
    if (g_traceHw) std::fprintf(stderr, "[hwtrace] write%d %08x = %08x\n", size, a, v);
    // The store queues and QACR are CPU state (the checker restores and compares them); everything else is a
    // hardware write, which the checker logs and, in a replay, withholds.
    const bool cpuState = (a >= 0xE0000000 && a < 0xE4000000) || a == reg::kSh4Qacr0 || a == reg::kSh4Qacr1;
    if (!cpuState) {
        if (g_hwWriteLog) {
            g_hwWriteLog->push_back(a);
            g_hwWriteLog->push_back(static_cast<uint32_t>(size));
            g_hwWriteLog->push_back(v);
        }
        if (g_hwWritesSuppressed) return;
    }
    // A write that changes what the CPU sees at once (an interrupt mask that makes a pending interrupt
    // deliverable) is more than a write-only effect: a replay that withholds it would go a different way.
    const bool windowBefore = interrupt_window();
    const auto pendingBefore = g_cpu.pendingIrq;
    write_device(a, v, size);
    if (raises_interrupt(windowBefore, pendingBefore)) ++g_hwOpaqueAccesses;
}

static void write_device(uint32_t a, uint32_t v, int size) {
    if (a >= 0xE0000000) {
        if (a >= reg::kSh4P4Begin) {
            p4_write(a, v, size);
            return;
        }
        if (a < 0xE4000000) {
            g_sq[(a >> 5) & 1][(a >> 2) & 7] = v;
            return;
        }
        if (a >= 0xF0000000) return;                  // cache / TLB arrays
        note_unhandled("p4x", a, v, size, true);
        return;
    }
    if ((a & 0xFC000000) == 0x7C000000) {
        uint8_t* p = g_ocram + (a & 0x1FFF);
        if (size == 1)
            *p = (uint8_t)v;
        else if (size == 2)
            wr<uint16_t>(p, (uint16_t)v);
        else
            wr<uint32_t>(p, v);
        return;
    }
    const uint32_t p = a & 0x1FFFFFFF;
    auto put = [&](uint8_t* q) {
        if (size == 1)
            *q = (uint8_t)v;
        else if (size == 2)
            wr<uint16_t>(q, (uint16_t)v);
        else
            wr<uint32_t>(q, v);
    };
    if (p >= 0x04000000 && p < 0x05000000) {
        ++g_vramPageGen[(p & 0x7FFFFF) >> 12];
        ++g_texEpoch;
        put(g_vram + (p & 0x7FFFFF));
        return;
    }
    if (p >= 0x05000000 && p < 0x06000000) {
        uint32_t o = vram32_to_64(p);
        ++g_vramPageGen[o >> 12];
        ++g_texEpoch;
        put(g_vram + o);
        return;
    }
    if (p >= 0x00800000 && p < 0x00A00000) {
        aica_aram_written(p & 0x1FFFFF);
        put(g_aram + (p & 0x1FFFFF));
        return;
    }
    if (p >= reg::kSystemBusBegin && p < reg::kSystemBusEnd) {
        holly_write(p, v, size);
        return;
    }
    if (p >= reg::kPvrBegin && p < reg::kPvrEnd) {
        pvr_write(p, v);
        return;
    }
    if (p >= reg::kAicaRegisters && p < reg::kAicaEnd) {
        aica_write(p, v, size);
        return;
    }
    if (p >= 0x10000000 && p < 0x10800000) {
        // Direct (non-SQ) TA FIFO writes: accumulate into 32-byte blocks.
        static uint8_t blk[32];
        static int fill = 0;
        uint8_t tmp[4];
        std::memcpy(tmp, &v, 4);
        for (int i = 0; i < size; ++i) {
            blk[fill++] = tmp[i];
            if (fill == 32) {
                ta_write_block(blk);
                fill = 0;
            }
        }
        return;
    }
    if (p >= 0x11000000 && p < 0x12000000) {
        uint8_t tmp[4];
        std::memcpy(tmp, &v, 4);
        ta_texture_write(p, tmp, size);
        return;
    }
    note_unhandled("mem", a, v, size, true);
}

uint8_t mem_rd8_slow(uint32_t a) { return (uint8_t)read_any(a, 1); }
uint16_t mem_rd16_slow(uint32_t a) { return (uint16_t)read_any(a, 2); }
uint32_t mem_rd32_slow(uint32_t a) { return read_any(a, 4); }
void mem_wr8_slow(uint32_t a, uint8_t v) { write_any(a, v, 1); }
void mem_wr16_slow(uint32_t a, uint16_t v) { write_any(a, v, 2); }
void mem_wr32_slow(uint32_t a, uint32_t v) { write_any(a, v, 4); }

FILE* g_callLog = nullptr;
static uint64_t g_callLogN = 0;
// VS2_CALLCOUNT=file: count calls per function instead of logging each one
// (development aid: which game functions a session actually runs).
static std::unordered_map<uint32_t, uint64_t>* g_callCounts = nullptr;
static const char* g_callCountPath = nullptr;
static void call_count_dump() {
    if (FILE* f = std::fopen(g_callCountPath, "w")) {
        for (auto& [a, n] : *g_callCounts) std::fprintf(f, "%08x %llu\n", a, (unsigned long long)n);
        std::fclose(f);
    }
}
void call_log(Sh4Ctx* c, uint32_t target) {
    if (g_callCounts) {
        ++(*g_callCounts)[target & 0x1FFFFFFF];
        return;
    }
    static const uint64_t from = getenv("VS2_CALLLOG_FROM") ? strtoull(getenv("VS2_CALLLOG_FROM"), nullptr, 10) : 0;
    if (g_frames < from) return;
    if (++g_callLogN > 30000000) {
        std::fclose(g_callLog);
        g_callLog = nullptr;
        return;
    }
    std::fprintf(g_callLog, "%08x r4=%08x r5=%08x r6=%08x r15=%08x\n", target & 0x1FFFFFFF, c->r[4], c->r[5], c->r[6],
                 c->r[15]);
}

void mem_init() {
    if (const char* p = getenv("VS2_CALLLOG")) g_callLog = std::fopen(p, "w");
    if (const char* p = getenv("VS2_CALLCOUNT")) {
        g_callCountPath = p;
        g_callCounts = new std::unordered_map<uint32_t, uint64_t>;
        g_callLog = std::fopen("/dev/null", "w");   // enables the call hook
        std::atexit(call_count_dump);
    }
}

}  // namespace vs2
